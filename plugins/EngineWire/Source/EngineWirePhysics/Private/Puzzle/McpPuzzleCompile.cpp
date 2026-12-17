// Copyright (c) 2025 EngineWire Contributors
//
// animation_physics compile_physics_puzzle (McpPuzzle.h). The search runs off the game thread as the audit's does
// (McpPuzzleHandlers.cpp); back on it, the level is read again and must still be the one searched. Everything that can
// refuse is checked before the first write: a replayed plan, and a proven fit for every bridge's plank; the director
// (McpPhysicsDirector::PlanDirector: the Blueprint it runs, and the placed one reused or replaced); the editor's
// current level, where the elements go, and every level holding the puzzle's earlier actors, inside the caller's paths;
// every label the puzzle places told apart and free; the materials' folder and the director's probe (McpPuzzleProbe.cpp).
// Then the assets are made and saved (the materials, the probe, the director Blueprint by McpBlueprintBehaviour::Author),
// and the level changes in one undo step: the puzzle's earlier elements (those wearing its tag) removed, its elements
// placed, its director reused or placed (PlaceDirector). A failure after the probe or the director's recipe was written
// puts them back as they were and takes the level step back; every refusal says which assets were saved and that the
// level was left as it was. A kept Play test replays the plan with probe characters (McpPuzzleFacts.cpp).

#include "Puzzle/McpPuzzleDirector.h"

#include "Components/PrimitiveComponent.h"
#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "Engine/Blueprint.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpFindings.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include "GameFramework/Actor.h"
#include "McpPhysicsDirector.h"
#include "Misc/PackageName.h"

namespace McpPuzzle
{
namespace
{
constexpr const TCHAR* CompileRole = TEXT("puzzle director");

/** What one compile writes, each name and path checked before the first write. */
struct FCompileTargets
{
    FString Prefix, Folder;
    FName Own; // the tag every actor of this puzzle wears, so a recompile finds exactly its own
    McpPhysicsDirector::FDirectorPlan Plan;
    FAssets Assets;
};

TArray<TSharedPtr<FJsonValue>> CompileNames(const TArray<FString>& Items)
{
    TArray<TSharedPtr<FJsonValue>> Out;
    for (const FString& Item : Items)
    {
        Out.Add(MakeShared<FJsonValueString>(Item));
    }
    return Out;
}

void CompileSetObjects(AActor& Director, const TCHAR* Name, const TArray<UObject*>& Items)
{
    if (const FArrayProperty* Array = CastField<FArrayProperty>(Director.GetClass()->FindPropertyByName(Name)))
    {
        const FObjectPropertyBase* Inner = CastField<FObjectPropertyBase>(Array->Inner);
        FScriptArrayHelper Helper(Array, Array->ContainerPtrToValuePtr<void>(&Director));
        Helper.Resize(Items.Num());
        for (int32 Index = 0; Inner && Index < Items.Num(); ++Index)
        {
            Inner->SetObjectPropertyValue(Helper.GetRawPtr(Index), Items[Index]);
        }
    }
}

/** The puzzle's earlier actors (those wearing Own) in every loaded level, hidden ones too. */
TArray<AActor*> CompileEarlier(UWorld& World, FName Own)
{
    TArray<AActor*> Out;
    for (TActorIterator<AActor> It(&World, AActor::StaticClass(), EActorIteratorFlags::SkipPendingKill); It; ++It)
    {
        if (IsValid(*It) && It->ActorHasTag(Own))
        {
            Out.Add(*It);
        }
    }
    return Out;
}

/** The level step's own checks: the editor's current level (the elements go there) and every level holding one of
 *  the puzzle's earlier actors (they are removed) inside the caller's paths, and every label the puzzle places told
 *  apart from the others and the director's, and answering to no actor the puzzle did not place. */
bool CompileLevelReady(UWorld& World, const FLayout& Layout, const FCompileTargets& T, FString& Why, FString& Code)
{
    bool bPermitted = World.GetCurrentLevel() && McpCapabilityPrincipal::ActiveRequestPermitsObject(World.GetCurrentLevel());
    for (const AActor* Earlier : CompileEarlier(World, T.Own))
    {
        bPermitted = bPermitted && McpCapabilityPrincipal::ActiveRequestPermitsObject(Earlier);
    }
    if (!bPermitted)
    {
        Why = TEXT("the editor's current level, where the puzzle's elements go, or a level holding this puzzle's earlier actors is outside this caller's paths.");
        Code = TEXT("PATH_NOT_PERMITTED");
        return false;
    }
    TSet<FString> Taken{T.Plan.Name};
    for (const FString& Label : Layout.Labels())
    {
        bool bAgain = false;
        Taken.Add(Label, &bAgain);
        const AActor* Named = bAgain ? nullptr : McpActorAnsweringTo(&World, Label);
        if (bAgain || (Named && !Named->ActorHasTag(T.Own)))
        {
            Why = bAgain ? FString::Printf(TEXT("two of the puzzle's actors would be labelled %s: name its crates, plates, gates and bridges apart (a bridge's hinge takes "
                                                "<name>_Hinge, the director Director)."),
                                           *Label)
                         : FString::Printf(TEXT("%s."), *McpActorNameTakenMessage(Label, *Named));
            Code = bAgain ? TEXT("INVALID_ARGUMENT") : TEXT("ACTOR_NAME_TAKEN");
            return false;
        }
    }
    return true;
}

/** Every check a compile makes before it writes: the level still the one searched, a replayed plan, every bridge
 *  proven, the director planned, the levels and labels usable, and every asset path usable. False with Why and Code. */
bool CompileReady(UWorld& World, const TSharedPtr<FJsonObject>& Payload, const FSearch& S, const FLayout& Layout, FCompileTargets& T, FString& Why, FString& Code)
{
    FSpec Now;
    FAsk Ask;
    bool bGenerate = false;
    if (!ReadSpec(World, Payload, Now, Ask, bGenerate, Why, Code))
    {
        return false;
    }
    if (!SameLevel(Now, S.Spec))
    {
        Why = TEXT("the platforms or the character changed while the puzzle was searched: compile it again."), Code = TEXT("LEVEL_CHANGED");
        return false;
    }
    const FString Verdict = VerdictOf(S, Code);
    if (!Code.IsEmpty())
    {
        Why = S.bGenerate && S.Made.Outcome != FGenerated::Placed ? FString::Printf(TEXT("no puzzle was placed (%s: %s)."), *Verdict, *S.Made.Why)
              : Code == TEXT("PROOF_FAULT")                         ? FString::Printf(TEXT("the plan failed its replay: %s."), *S.Plan.ReplayWhy)
              : Code == TEXT("PUZZLE_UNSOLVABLE")                   ? FString::Printf(TEXT("the puzzle has no solution within %d actions."), S.Spec.Horizon)
              : Code == TEXT("PUZZLE_TIMEOUT")                      ? FString::Printf(TEXT("the search ran out of its %g seconds."), S.Spec.BudgetSeconds)
                                                                    : FString::Printf(TEXT("the planner failed: %s"), *S.Plan.Fault);
        return false;
    }
    for (int32 R = 0; R < S.Spec.Bridges.Num(); ++R)
    {
        if (!Layout.Fits[R].bFits)
        {
            Why = FString::Printf(TEXT("bridge %s is not proven to fit, so its plank has nowhere to stand: %s."), *S.Spec.Bridges[R].Name, *Layout.Fits[R].Why);
            Code = TEXT("BRIDGE_UNPROVEN");
            return false;
        }
    }
    McpPhysicsDirector::FDirectorAsk Director;
    Director.Name = T.Prefix + TEXT("_Director"), Director.GivenPath = GetJsonStringField(Payload, TEXT("blueprintPath"), FString());
    Director.Root = TEXT("/Game/Puzzle"), Director.Role = CompileRole;
    // a director this compiler placed wears the puzzles' tag and holds their gates, whatever Blueprint it runs
    Director.IsKind = [](const AActor& Actor) { return Actor.ActorHasTag(FName(Tag)) && Actor.GetClass()->FindPropertyByName(Vars::Gates) != nullptr; };
    return McpPhysicsDirector::PlanDirector(World, Director, T.Plan, Why, Code) && CompileLevelReady(World, Layout, T, Why, Code) &&
           CheckAssets(T.Folder, T.Assets, Why, Code) && CheckProbe(S.Spec, World, T.Plan.Path, T.Assets, Why, Code);
}

void CompileSearched(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket, FSearch& S)
{
    UWorld* World = PuzzleWorld(Bridge, RequestId, Socket);
    if (!World)
    {
        return;
    }
    const TSharedPtr<FJsonObject> Out = Report(S);
    FCompileTargets T;
    T.Prefix = GetJsonStringField(Payload, TEXT("actorName"), TEXT("Puzzle"));
    T.Own = FName(*FString::Printf(TEXT("%s:%s"), Tag, *T.Prefix.Left(200)));
    const FString OwnFolder = FPackageName::GetLongPackagePath(McpPhysicsDirector::OwnBlueprintPath(*World, TEXT("/Game/Puzzle"), T.Prefix + TEXT("_Director")));
    T.Folder = GetJsonStringField(Payload, TEXT("puzzleFolder"), OwnFolder);
    FLayout Layout = LayoutOf(S.Spec, S.M, S.Plan, T.Prefix, FMath::Abs(World->GetGravityZ()));
    FString Why, Code;
    const bool bNamed = !T.Prefix.IsEmpty() && T.Prefix.Len() <= 200;
    if (!bNamed || !CompileReady(*World, Payload, S, Layout, T, Why, Code))
    {
        Bridge.SendAutomationResponse(Socket, RequestId, false, TEXT("Nothing was written: ") + (bNamed ? Why : FString(TEXT("actorName takes 1 to 200 characters."))), Out,
                                      bNamed ? Code : FString(TEXT("INVALID_ARGUMENT")));
        return;
    }
    TArray<FString> Saved;
    FProbeBefore ProbeBefore;
    McpPhysicsDirector::FRecipeBefore RecipeBefore(nullptr); // holds the director's recipe once Author is about to write it
    auto Refuse = [&](const FString& What, const FString& WhatCode) {
        // what was rewritten is put back first, so the puzzle in the level runs and tests as it did
        const FString Back = RecipeBefore.PutBack() + ProbeBefore.PutBack();
        Out->SetArrayField(TEXT("saved"), CompileNames(Saved));
        const FString Kept = Saved.Num() > 0 ? FString::Printf(TEXT(" Saved before it stopped: %s."), *FString::Join(Saved, TEXT(", "))) : FString(TEXT(" Nothing was saved."));
        Bridge.SendAutomationResponse(Socket, RequestId, false, What + TEXT(" The level was left as it was.") + Back + Kept, Out, WhatCode);
    };
    // the assets first, each saved: no save may fall inside the level's undo step
    TArray<UMaterialInterface*> Looks;
    UClass* Probe = MakeLooks(Bridge, RequestId, T.Assets, Looks, Saved, Why, Code) ? MakeProbe(S.Spec, *World, T.Assets, ProbeBefore, Saved, Why, Code) : nullptr;
    UBlueprint* Blueprint = Probe ? McpPhysicsDirector::ActorBlueprint(T.Plan.Path, true, CompileRole, Why, Code) : nullptr;
    if (!Blueprint)
    {
        Refuse(Why, Code);
        return;
    }
    Layout.Data.ProbeClass = Probe->GetPathName();
    RecipeBefore = McpPhysicsDirector::FRecipeBefore(Blueprint);
    const McpBlueprintBehaviour::FAuthorResult Written =
        McpBlueprintBehaviour::Author(Bridge, RequestId, Socket, Blueprint->GetPathName(), DirectorRecipe(Layout.Data), RecipeBefore.Snapshot());
    if (!McpPhysicsDirector::AuthoredAndSaved(Written, *Blueprint, Why, Code))
    {
        Out->SetObjectField(TEXT("authoring"), Written.Report);
        Refuse(FString::Printf(TEXT("The director Blueprint %s was not written: %s"), *Blueprint->GetPathName(), *Why), Code);
        return;
    }
    Saved.Add(Blueprint->GetOutermost()->GetName());
    // the level, in one undo step: the puzzle's earlier elements removed, its elements placed and its director reused
    // or placed (found again by name: the Blueprint's compile reinstanced a director running it)
    FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Compile Physics Puzzle")), EMcpMutationDurability::EditorStateOnly, TArray<UObject*>());
    const FPlatform& First = S.Spec.Platforms[S.Spec.Start];
    const AActor* Was = McpActorAnsweringTo(World, T.Plan.Name);
    const FTransform DirectorAt = Was ? Was->GetActorTransform() : FTransform(FVector(First.Min.X, First.Min.Y, First.Top + 300.0));
    TArray<FString> Removed;
    for (AActor* Earlier : CompileEarlier(*World, T.Own))
    {
        if (Earlier != Was)
        {
            Removed.Add(Earlier->GetActorLabel());
            Earlier->Modify();
            World->EditorDestroyActor(Earlier, true);
        }
    }
    FBuilt Built;
    const bool bPlaced = PlaceLayout(*World, Layout, Looks, T.Own, Built, Why);
    AActor* Director = bPlaced ? McpPhysicsDirector::PlaceDirector(*World, T.Plan, Blueprint->GeneratedClass, DirectorAt) : nullptr;
    if (!Director)
    {
        Transaction.TakeBack();
        Refuse(bPlaced ? FString(TEXT("The director could not be placed in the level.")) : Why, TEXT("SPAWN_FAILED"));
        return;
    }
    if (T.Plan.bReplace)
    {
        Removed.Add(T.Plan.Name);
    }
    Director->Modify();
    Director->Tags.AddUnique(FName(Tag)), Director->Tags.AddUnique(T.Own);
    CompileSetObjects(*Director, Vars::Gates, TArray<UObject*>(Built.Gates));
    TArray<UObject*> Bodies;
    for (UPrimitiveComponent* Body : Built.PlankBodies)
    {
        Bodies.Add(Body);
    }
    CompileSetObjects(*Director, Vars::Planks, Bodies);
    McpPhysicsDirector::StampLevelBuild(*Director, Vars::Build);
    Director->MarkPackageDirty();
    Transaction.DescribeInto(Out);
    TArray<FString> Placed;
    for (const TArray<FBlock>* Kind : {&Layout.Crates, &Layout.Plates, &Layout.Gates, &Layout.Planks})
    {
        for (const FBlock& Block : *Kind) Placed.Add(Block.Label);
    }
    Out->SetStringField(TEXT("blueprintPath"), Blueprint->GetPathName());
    Out->SetStringField(TEXT("director"), Director->GetActorLabel());
    Out->SetStringField(TEXT("probeClass"), Probe->GetPathName());
    Out->SetArrayField(TEXT("placed"), CompileNames(Placed));
    Out->SetArrayField(TEXT("removed"), CompileNames(Removed));
    Out->SetArrayField(TEXT("saved"), CompileNames(Saved));
    Out->SetNumberField(TEXT("replaySeconds"), McpFindings::Round(Layout.Data.EndsAt, 0.01));
    KeepPlayTest(*Out, Payload, S.Spec, S.Plan, Layout, T.Plan.Name, Probe->GetPathName());
    Bridge.SendAutomationResponse(Socket, RequestId, true,
                                  FString::Printf(TEXT("Puzzle compiled: %d steps to %s over %d platforms, %d crates, %d plates, %d gates and %d bridges, driven by %s."), S.Plan.Steps.Num(),
                                                  *S.Spec.Platforms[S.Spec.Goal].Name, S.Spec.Platforms.Num(), S.Spec.Crates.Num(), S.Spec.Plates.Num(), S.Spec.Gates.Num(),
                                                  S.Spec.Bridges.Num(), *T.Plan.Name),
                                  Out);
}
} // namespace

bool HandleCompilePuzzle(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    return SearchOffThread(Bridge, RequestId, Payload, Socket, TEXT("animation_physics compile_physics_puzzle"),
                           [RequestId, Payload, Socket](UEngineWireSubsystem& Self, FSearch& S) { CompileSearched(Self, RequestId, Payload, Socket, S); });
}
} // namespace McpPuzzle
