// Copyright (c) 2025 EngineWire Contributors
//
// animation_physics compile_physics_puzzle (McpPuzzle.h). The search runs off the game thread as the audit's does
// (McpPuzzleHandlers.cpp); back on it, the level is read again and must still be the one searched. A puzzle with no
// replayed plan, or with a bridge whose plank is not proven to fit, is refused; every asset path, the director Blueprint
// (one of the puzzle's own unless blueprintPath names one, which then may serve no other actor) and every label the
// puzzle places is checked. All of that comes before the first write. Then the assets are made and saved
// (McpPuzzleAssets.cpp: the materials and the probe character; the director Blueprint by McpBlueprintBehaviour::Author),
// and the level changes in one undo step: the puzzle's own earlier actors (those wearing its tag) removed, its elements
// and director placed. A failure once that step is open takes it back; every refusal says which assets were already
// saved and that the level was left as it was. A kept Play test replays the plan with probe characters.

#include "Puzzle/McpPuzzleDirector.h"

#include "Components/PrimitiveComponent.h"
#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "Domains/Play/Tests/McpPlayTests.h"
#include "Engine/Blueprint.h"
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Actors/McpActorSpawnHelpers.h"
#include "Foundation/BridgeHelpers/Responses/McpFindings.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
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
    FString Prefix, Folder, DirectorName, BlueprintPath;
    FName Own;                       // the tag every actor of this puzzle wears, so a recompile finds exactly its own
    UBlueprint* Blueprint = nullptr; // the director Blueprint, when one is there already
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

/** Every check a compile makes before it writes: the level still the one searched, a replayed plan, every bridge
 *  proven, and every asset path, the director Blueprint and every label usable. False with Why and Code. */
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
    if (!McpPhysicsDirector::CanHoldActorBlueprint(T.BlueprintPath, CompileRole, Why, Code))
    {
        return false;
    }
    FString Absent, AbsentCode;
    T.Blueprint = McpPhysicsDirector::ActorBlueprint(T.BlueprintPath, false, CompileRole, Absent, AbsentCode);
    const FName Own = T.Own;
    if (T.Blueprint && !McpPhysicsDirector::Claim(*T.Blueprint, World, [Own](const AActor& Actor) { return Actor.ActorHasTag(Own); }, CompileRole, Why, Code))
    {
        return false;
    }
    if (!CheckAssets(S.Spec, T.Folder, T.Prefix, T.Assets, Why, Code))
    {
        return false;
    }
    // no label the puzzle places may name an actor it did not place (one the caller may see; others are never named)
    TArray<FString> Labels = Layout.Labels();
    Labels.Add(T.DirectorName);
    for (const FString& Label : Labels)
    {
        const AActor* Named = FindActorByNameInWorldForMcp(&World, Label, true);
        if (Named && !Named->ActorHasTag(T.Own))
        {
            Why = FString::Printf(TEXT("%s already names an actor this puzzle did not place: give actorName another prefix, or rename that actor."), *Label);
            Code = TEXT("ACTOR_NAME_TAKEN");
            return false;
        }
    }
    return true;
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
    T.DirectorName = T.Prefix + TEXT("_Director");
    T.Own = FName(*FString::Printf(TEXT("%s:%s"), Tag, *T.Prefix.Left(200)));
    const FString OwnPath = McpPhysicsDirector::OwnBlueprintPath(*World, TEXT("/Game/Puzzle"), T.DirectorName);
    T.BlueprintPath = GetJsonStringField(Payload, TEXT("blueprintPath"), OwnPath);
    T.Folder = GetJsonStringField(Payload, TEXT("puzzleFolder"), FPackageName::GetLongPackagePath(OwnPath));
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
    auto Refuse = [&](const FString& What, const FString& WhatCode) {
        Out->SetArrayField(TEXT("saved"), CompileNames(Saved));
        const FString Kept = Saved.Num() > 0 ? FString::Printf(TEXT(" Saved before it stopped: %s."), *FString::Join(Saved, TEXT(", "))) : FString(TEXT(" Nothing was saved."));
        Bridge.SendAutomationResponse(Socket, RequestId, false, What + Kept + TEXT(" The level was left as it was."), Out, WhatCode);
    };
    // the assets first, each saved: no save may fall inside the level's undo step
    TArray<UMaterialInterface*> Looks;
    UClass* Probe = MakeLooks(Bridge, RequestId, T.Assets, Looks, Saved, Why, Code) ? MakeProbe(S.Spec, *World, T.Assets, Saved, Why, Code) : nullptr;
    UBlueprint* Blueprint = !Probe ? nullptr : T.Blueprint ? T.Blueprint : McpPhysicsDirector::ActorBlueprint(T.BlueprintPath, true, CompileRole, Why, Code);
    if (!Blueprint)
    {
        Refuse(Why, Code);
        return;
    }
    Layout.Data.ProbeClass = Probe->GetPathName();
    const McpBlueprintBehaviour::FAuthorResult Written = McpBlueprintBehaviour::Author(Bridge, RequestId, Socket, Blueprint->GetPathName(), DirectorRecipe(Layout.Data));
    if (!McpPhysicsDirector::AuthoredAndSaved(Written, *Blueprint, Why, Code))
    {
        Out->SetObjectField(TEXT("authoring"), Written.Report);
        Refuse(FString::Printf(TEXT("The director Blueprint %s was not written: %s"), *Blueprint->GetPathName(), *Why), Code);
        return;
    }
    Saved.Add(Blueprint->GetOutermost()->GetName());
    // the level, in one undo step: the puzzle's own earlier actors removed, its elements and director placed
    FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Compile Physics Puzzle")), EMcpMutationDurability::EditorStateOnly, TArray<UObject*>());
    const FPlatform& First = S.Spec.Platforms[S.Spec.Start];
    FVector DirectorAt(First.Min.X, First.Min.Y, First.Top + 300.0);
    TArray<FString> Removed;
    for (AActor* Actor : McpHandlerUtils::GetAllLevelActors())
    {
        if (IsValid(Actor) && Actor->ActorHasTag(T.Own))
        {
            DirectorAt = Actor->GetActorLabel() == T.DirectorName ? Actor->GetActorLocation() : DirectorAt;
            Removed.Add(Actor->GetActorLabel());
            World->EditorDestroyActor(Actor, true);
        }
    }
    FBuilt Built;
    const bool bPlaced = PlaceLayout(*World, Layout, Looks, T.Own, Built, Why);
    AActor* Director = bPlaced ? McpSpawnActorInWorld<AActor>(World, Blueprint->GeneratedClass, DirectorAt, FRotator::ZeroRotator, T.DirectorName) : nullptr;
    if (!Director)
    {
        Transaction.TakeBack();
        Refuse(bPlaced ? FString(TEXT("The director could not be placed in the level.")) : Why, TEXT("SPAWN_FAILED"));
        return;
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
    // the Play test: the probes are spawned high above the level, parked, and launched in turn as the plan replays; a
    // test that would stop holding before the replay ends is not kept
    const double Hold = Layout.Data.EndsAt + 1.0;
    const double Asked = GetJsonNumberField(Payload, TEXT("playTestHoldSeconds"), Hold);
    if (GetJsonBoolField(Payload, TEXT("keepPlayTest"), false) && (Hold > 60.0 || Asked < Hold))
    {
        const TSharedPtr<FJsonObject> NotKept = MakeShared<FJsonObject>();
        NotKept->SetBoolField(TEXT("kept"), false);
        NotKept->SetStringField(TEXT("why"), Hold > 60.0 ? FString::Printf(TEXT("the plan's replay takes %.1f game seconds, more than the 60 a Play test holds"), Hold)
                                                         : FString::Printf(TEXT("playTestHoldSeconds (%g) ends before the plan's replay (%.1f game seconds)"), Asked, Hold));
        Out->SetObjectField(TEXT("playTest"), NotKept);
    }
    else
    {
        TArray<McpPlayTests::FSpawn> Spawns;
        for (const FVector& Park : Layout.Parks)
        {
            McpPlayTests::FSpawn Spawn;
            Spawn.Class = Probe->GetPathName(), Spawn.Location = Park;
            Spawns.Add(Spawn);
        }
        McpPlayTests::KeepCompiledInto(*Out, Payload, TEXT("animation_physics.compile_physics_puzzle"), PlayFacts(S.Spec, S.Plan, Layout, T.DirectorName, Hold), Hold, Spawns);
    }
    Bridge.SendAutomationResponse(Socket, RequestId, true,
                                  FString::Printf(TEXT("Puzzle compiled: %d steps to %s over %d platforms, %d crates, %d plates, %d gates and %d bridges, driven by %s."), S.Plan.Steps.Num(),
                                                  *S.Spec.Platforms[S.Spec.Goal].Name, S.Spec.Platforms.Num(), S.Spec.Crates.Num(), S.Spec.Plates.Num(), S.Spec.Gates.Num(),
                                                  S.Spec.Bridges.Num(), *T.DirectorName),
                                  Out);
}
} // namespace

bool HandleCompilePuzzle(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    return SearchOffThread(Bridge, RequestId, Payload, Socket, TEXT("animation_physics compile_physics_puzzle"),
                           [RequestId, Payload, Socket](UEngineWireSubsystem& Self, FSearch& S) { CompileSearched(Self, RequestId, Payload, Socket, S); });
}
} // namespace McpPuzzle
