// Copyright (c) 2025 EngineWire Contributors
//
// animation_physics audit_physics_puzzle and compile_physics_puzzle (McpPuzzle.h). The audit reads the call
// (McpPuzzleSpec.cpp), proves the moves (McpPuzzleReach.cpp), places the elements when asked to generate them, plans
// with clingo (McpPuzzleSolve.cpp) and reports, writing nothing. The compile does the same, refuses a puzzle with no
// replayed plan, then places the elements (McpPuzzleBuild.cpp), writes and places the director (McpPuzzleRecipe.cpp)
// and keeps a Play test that replays the plan with probe characters: each jump's probe lands on its platform, each
// gate stands open or shut as the plan leaves it, and each dropped bridge's plank rests at its proven pitch.

#include "Puzzle/McpPuzzleDirector.h"

#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "Domains/Play/Tests/McpPlayTests.h"
#include "Editor.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/Blueprint.h"
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Actors/McpActorSpawnHelpers.h"
#include "Foundation/BridgeHelpers/Responses/McpFindings.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "GameFramework/Actor.h"
#include "McpPhysicsDirector.h"
#include "Misc/PackageName.h"

namespace McpPuzzle
{
namespace
{
constexpr const TCHAR* DefaultPath = TEXT("/Game/Puzzle/BP_PuzzleDirector");
constexpr double StepSeconds = 1.5;

UWorld* PuzzleWorld(UEngineWireSubsystem& Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    if (!World || McpHandlerUtils::IsPlaySessionRunning())
    {
        Bridge.SendAutomationError(Socket, RequestId, World ? TEXT("Stop Play first: the puzzle is read from the editor level.") : TEXT("No editor world."), World ? TEXT("PIE_ACTIVE") : TEXT("EDITOR_NOT_READY"));
        return nullptr;
    }
    return World;
}

/** The call read, its elements generated when asked, and planned; null with the refusal sent. */
TSharedPtr<FJsonObject> ReadAndPlan(UEngineWireSubsystem& Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, UWorld& World, const TSharedPtr<FJsonObject>& Payload,
                                    FSpec& Spec, FMoves& M, FPlan& Plan, bool& bPlaced)
{
    FAsk Ask;
    bool bGenerate = false;
    FString Why, Code;
    if (!ReadSpec(World, Payload, Spec, Ask, bGenerate, Why, Code))
    {
        Bridge.SendAutomationError(Socket, RequestId, Why, Code);
        return nullptr;
    }
    M = MovesOf(Spec);
    bPlaced = true;
    FGenerated Made;
    if (bGenerate)
    {
        Made = Generate(Spec, M, Ask);
        bPlaced = Made.bOk;
    }
    if (!bPlaced)
    {
        // nothing placed: the report carries the moves and the generation rules that cannot all hold
        Plan.Verdict = FPlan::Unsolvable;
    }
    else
    {
        Plan = Solve(Spec, M);
    }
    const TSharedPtr<FJsonObject> Out = Report(Spec, M, Plan);
    if (bGenerate)
    {
        const TSharedPtr<FJsonObject> Gen = MakeShared<FJsonObject>();
        Gen->SetBoolField(TEXT("placed"), Made.bOk);
        Gen->SetNumberField(TEXT("seed"), Ask.Seed);
        Gen->SetNumberField(TEXT("rounds"), Made.Rounds);
        if (!Made.bOk)
        {
            Gen->SetStringField(TEXT("why"), Made.Error);
            TArray<TSharedPtr<FJsonValue>> Rules;
            for (const FString& R : Made.Conflict) Rules.Add(MakeShared<FJsonValueString>(R));
            Gen->SetArrayField(TEXT("conflictingRules"), Rules);
        }
        Out->SetObjectField(TEXT("generated"), Gen);
    }
    if (!Plan.Fault.IsEmpty())
    {
        Out->SetStringField(TEXT("error"), Plan.Fault);
    }
    return Out;
}

void SetObjects(AActor& Director, const TCHAR* Name, const TArray<UObject*>& Items)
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

} // namespace

bool HandleAuditPuzzle(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    UWorld* World = PuzzleWorld(Bridge, RequestId, Socket);
    FSpec Spec;
    FMoves M;
    FPlan Plan;
    bool bPlaced = false;
    const TSharedPtr<FJsonObject> Out = World ? ReadAndPlan(Bridge, RequestId, Socket, *World, Payload, Spec, M, Plan, bPlaced) : nullptr;
    if (!Out)
    {
        return true;
    }
    McpHandlerUtils::MarkNoAssetsChanged(Out);
    Bridge.SendAutomationResponse(Socket, RequestId, true,
                                  FString::Printf(TEXT("Puzzle on %d platforms is %s%s (nothing written)."), Spec.Platforms.Num(), *GetJsonStringField(Out, TEXT("verdict")),
                                                  Plan.Verdict == FPlan::Solvable ? *FString::Printf(TEXT(" in %d steps"), Plan.Steps.Num()) : TEXT("")),
                                  Out);
    return true;
}

bool HandleCompilePuzzle(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    UWorld* World = PuzzleWorld(Bridge, RequestId, Socket);
    FSpec Spec;
    FMoves M;
    FPlan Plan;
    bool bPlaced = false;
    const TSharedPtr<FJsonObject> Report = World ? ReadAndPlan(Bridge, RequestId, Socket, *World, Payload, Spec, M, Plan, bPlaced) : nullptr;
    if (!Report)
    {
        return true;
    }
    if (Plan.Verdict != FPlan::Solvable || !Plan.bReplayed)
    {
        const FString Why = !bPlaced ? TEXT("No placement of the asked elements makes a puzzle that needs them all; nothing was written.")
                            : Plan.Verdict == FPlan::Unsolvable ? TEXT("The puzzle has no solution within the horizon; nothing was written.")
                            : Plan.Verdict == FPlan::Timeout    ? TEXT("The planner ran out of time; nothing was written.")
                            : Plan.Verdict == FPlan::Solvable   ? TEXT("The plan failed its replay; nothing was written.")
                                                                : TEXT("The planner failed; nothing was written.");
        const TCHAR* Code = Plan.Verdict == FPlan::Timeout ? TEXT("PUZZLE_TIMEOUT") : Plan.Verdict == FPlan::Solvable ? TEXT("PROOF_FAULT") : Plan.Verdict == FPlan::Error ? TEXT("PUZZLE_ERROR") : TEXT("PUZZLE_UNSOLVABLE");
        Bridge.SendAutomationResponse(Socket, RequestId, false, Why, Report, Code);
        return true;
    }
    const FString Prefix = GetJsonStringField(Payload, TEXT("actorName"), TEXT("Puzzle"));
    const FString Folder = GetJsonStringField(Payload, TEXT("puzzleFolder"), TEXT("/Game/Puzzle/") + FPackageName::GetShortName(World->GetOutermost()->GetName()));
    FString Why, Code;
    FBuilt Built;
    if (!BuildLevel(Bridge, RequestId, *World, Spec, M, Prefix, Folder, Built, Why, Code))
    {
        Bridge.SendAutomationResponse(Socket, RequestId, false, FString::Printf(TEXT("The puzzle was planned, but its elements were not placed: %s"), *Why), Report, Code);
        return true;
    }
    UClass* Probe = ProbeClass(Spec, *World, Folder, Why);
    if (!Probe)
    {
        Bridge.SendAutomationResponse(Socket, RequestId, false, FString::Printf(TEXT("The puzzle was placed, but its probe character was not made: %s"), *Why), Report, TEXT("PROBE_FAILED"));
        return true;
    }
    TArray<FVector> Parks;
    Built.Data.ProbeClass = Probe->GetPathName();
    ReplayOf(Spec, M, Plan, Built, StepSeconds, FMath::Abs(World->GetGravityZ()), Built.Data, Parks);
    UBlueprint* Blueprint = McpPhysicsDirector::ActorBlueprint(GetJsonStringField(Payload, TEXT("blueprintPath"), DefaultPath), true, TEXT("puzzle director"), Why, Code);
    if (!Blueprint)
    {
        Bridge.SendAutomationError(Socket, RequestId, Why, Code);
        return true;
    }
    McpBlueprintBehaviour::FAuthorResult Written = McpBlueprintBehaviour::Author(Bridge, RequestId, Socket, Blueprint->GetPathName(), DirectorRecipe(Built.Data));
    if (!Written.bApplied)
    {
        Bridge.SendAutomationResponse(Socket, RequestId, false, Written.Message, Written.Report, Written.ErrorCode);
        return true;
    }
    const FString Name = Prefix + TEXT("_Director");
    const FPlatform& First = Spec.Platforms[Spec.Start];
    AActor* Director = McpPhysicsDirector::Placed(*World, Blueprint->GeneratedClass, Name);
    Director = Director ? Director : SpawnActorInEditorWorld<AActor>(Blueprint->GeneratedClass, FVector(First.Min.X, First.Min.Y, First.Top + 300.0), FRotator::ZeroRotator, Name);
    if (!Director)
    {
        Bridge.SendAutomationResponse(Socket, RequestId, false, TEXT("The puzzle director Blueprint was written, but it could not be placed in the level."), Report, TEXT("SPAWN_FAILED"));
        return true;
    }
    Director->Modify();
    Director->Tags.AddUnique(FName(Tag));
    SetObjects(*Director, Vars::Gates, TArray<UObject*>(Built.Gates));
    TArray<UObject*> Bodies;
    for (UPrimitiveComponent* Body : Built.PlankBodies) Bodies.Add(Body);
    SetObjects(*Director, Vars::Planks, Bodies);
    Director->MarkPackageDirty();
    Report->SetStringField(TEXT("blueprintPath"), Blueprint->GetPathName());
    Report->SetStringField(TEXT("director"), Director->GetActorLabel());
    Report->SetStringField(TEXT("probeClass"), Probe->GetPathName());
    Report->SetNumberField(TEXT("replayStepSeconds"), StepSeconds);
    TArray<TSharedPtr<FJsonValue>> Placed;
    for (const TArray<AActor*>* Kind : {&Built.Crates, &Built.Plates, &Built.Gates, &Built.Planks})
    {
        for (const AActor* Actor : *Kind) Placed.Add(MakeShared<FJsonValueString>(Actor->GetActorLabel()));
    }
    Report->SetArrayField(TEXT("placed"), Placed);
    // the Play test: the probes are spawned high above the level, parked, and launched in turn as the plan replays
    const double Last = Built.Data.Steps.Num() > 0 ? Built.Data.Steps.Last().At : 0.0;
    const double Hold = FMath::Min(60.0, FMath::Max(Last + 4.0, Built.Data.SettleAt + 2.0));
    TArray<McpPlayTests::FSpawn> Spawns;
    for (const FVector& Park : Parks)
    {
        McpPlayTests::FSpawn S;
        S.Class = Probe->GetPathName(), S.Location = Park;
        Spawns.Add(S);
    }
    const FString Label = Director->GetActorLabel();
    TArray<FString> Facts;
    if (!Label.Contains(TEXT(" ")) && !Label.Contains(TEXT(".")))
    {
        Facts = PlayFacts(Spec, Plan, Built, Label, Hold);
    }
    McpPlayTests::KeepCompiledInto(*Report, Payload, TEXT("animation_physics.compile_physics_puzzle"), Facts, Hold, Spawns);
    Bridge.SendAutomationResponse(Socket, RequestId, true,
                                  FString::Printf(TEXT("Puzzle compiled: %d steps to %s over %d platforms, %d crates, %d plates, %d gates and %d bridges, driven by %s."), Plan.Steps.Num(),
                                                  *Spec.Platforms[Spec.Goal].Name, Spec.Platforms.Num(), Spec.Crates.Num(), Spec.Plates.Num(), Spec.Gates.Num(), Spec.Bridges.Num(), *Label),
                                  Report);
    return true;
}
} // namespace McpPuzzle
