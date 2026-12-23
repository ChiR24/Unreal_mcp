// Copyright (c) 2025 EngineWire Contributors
//
// build_environment compile_interior (McpInterior.h): the room and its pieces read, the floor pieces laid out by CP-SAT
// with the nav mesh in the loop (McpInteriorSolve.cpp, McpInteriorLoop.cpp), what stands on another annealed onto it with
// the relations it takes part in (McpArrange), all spawned or moved in one undo step, and the proof: audit_interior on
// what stands. A piece is a static mesh sized as asked or an actor already in the level; its front is its +X. The call is
// read here on the game thread and solved here on a worker (McpInteriorJob.h); McpInteriorCommit.cpp lays it.

#include "Domains/Environment/Interiors/McpInteriorJob.h"

#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "GameFramework/Actor.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "HAL/PlatformTime.h"

namespace McpInterior
{
namespace
{
McpArrange::FBody BodyOf(const FAsked& Asked)
{
    McpArrange::FBody Body;
    Body.Shape = Asked.Name;
    Body.Location = Asked.Location;
    Body.Yaw = FMath::DegreesToRadians(Asked.Yaw);
    Body.LocalCenter = Asked.Local.GetCenter();
    Body.Half = Asked.Local.GetExtent();
    Body.Seed = Asked.Location;
    Body.SeedYaw = Body.Yaw;
    return Body;
}

// Floor pieces where the layout put them; the rest annealed onto what they stand on, within Seconds.
int32 Settle(FCompileJob& Job, double Seconds)
{
    TArray<FAsked>& Asked = Job.Asked;
    const auto IndexOf = [&Asked](const FString& Name) { return Asked.IndexOfByPredicate([&](const FAsked& One) { return One.Name == Name; }); };
    TArray<McpArrange::FBody> Bodies;
    for (FAsked& One : Asked)
    {
        if (One.Floor == INDEX_NONE) continue;
        const FPose& Pose = Job.Layout.Chosen[One.Floor];
        One.Yaw = FMath::RadiansToDegrees(Pose.Foot.Yaw);
        One.Location = LocationAt(One, Pose, Job.Spec.Room.FloorZ);
    }
    for (FAsked& One : Asked) Bodies.Add(BodyOf(One));
    // Each stacked piece seeded on the top of what it stands on, once that is seeded (a vase on a book on a desk):
    // in order of height in its stack (ReadItems refused loops).
    TArray<bool> Seeded;
    for (const FAsked& One : Asked) Seeded.Add(One.Floor != INDEX_NONE);
    for (bool bMore = true; bMore;)
    {
        bMore = false;
        for (int32 Index = 0; Index < Asked.Num(); ++Index)
        {
            const int32 Under = Seeded[Index] ? INDEX_NONE : IndexOf(Asked[Index].On);
            if (Under == INDEX_NONE || !Seeded[Under]) continue;
            const McpBoxSat::FFootprint Top = McpArrange::Footprint(Bodies[Under]);
            Bodies[Index].Location = FVector(Top.Center, McpArrange::Heights(Bodies[Under]).Y);
            Bodies[Index].Seed = Bodies[Index].Location;
            Bodies[Index].bMover = true;
            Seeded[Index] = bMore = true;
        }
    }
    const McpArrange::FSolve Settled = McpArrange::Solve(Bodies, Job.Goals, Job.Spec.Seed, 4000 * FMath::Max(1, Asked.Num() - Job.Spec.Items.Num()), Seconds);
    for (int32 Index = 0; Index < Asked.Num(); ++Index)
    {
        Asked[Index].Location = Bodies[Index].Location;
        Asked[Index].Yaw = FMath::RadiansToDegrees(Bodies[Index].Yaw);
    }
    return Settled.Steps;
}

// Field of Payload as a whole number from Low to High (Default when not sent): false, with why, for any other.
bool WholeIn(const TSharedPtr<FJsonObject>& Payload, const TCHAR* Field, double Default, double Low, double High, int32& Out, FString& Why)
{
    double Value = Default;
    Payload->TryGetNumberField(Field, Value);
    if (!FMath::IsFinite(Value) || Value != FMath::RoundToDouble(Value) || Value < Low || Value > High)
    {
        Why = FString::Printf(TEXT("%s must be a whole number from %.0f to %.0f."), Field, Low, High);
        return false;
    }
    Out = static_cast<int32>(Value);
    return true;
}

// The level's nav mesh set to the cells the room holds on: an edit of the level, so made in the call's brackets.
void FitLevel(FCompileJob& Job)
{
    Job.bFitAsked = true;
    const double Was = Job.Spec.Room.Agent.CellSize;
    const McpAnytime::FMeterScope Scope(Job.Meter);
    McpAnytime::OnGameThread([&Job]() { Job.bFitted = FitCells(Job.World.Get(), Job.Spec, Job.Cell, Job.AskedWalkway, Job.FitWhy); });
    if (Job.bFitted && Job.FittedFrom <= 0.0) Job.FittedFrom = Was;
}

// The solve on a worker, then its commit. navCells "fit" has the level's nav mesh set once the first half found the cells
// the room holds on, while the room still stands as read (when not, the commit reads it again), and the solve goes on.
void SolveAndCommit(UEngineWireSubsystem& Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, const TSharedRef<FCompileJob, ESPMode::ThreadSafe>& Job)
{
    const TWeakObjectPtr<UEngineWireSubsystem> WeakBridge(&Bridge);
    McpAnytime::Launch(
        Job->Meter, {RequestId, TEXT("build_environment compile_interior")}, [Job]() { SolveJob(*Job); },
        [Job, WeakBridge, RequestId, Socket]() {
            UEngineWireSubsystem* Owner = WeakBridge.Get();
            if (Owner && Job->bFit && Job->Cell > 0.0 && !Job->bFitAsked && SnapshotOf(*Job) == Job->Snapshot)
            {
                FitLevel(*Job);
                SolveAndCommit(*Owner, RequestId, Socket, Job);
                return;
            }
            if (Owner) CommitJob(*Owner, RequestId, Socket, *Job);
            Job->Keep.Reset();
        });
}
} // namespace

bool StartCompile(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket, int32 Redone, double FittedFrom)
{
    const TSharedRef<FCompileJob, ESPMode::ThreadSafe> Job = MakeShared<FCompileJob, ESPMode::ThreadSafe>();
    Job->Start = FPlatformTime::Seconds();
    Job->Redone = Redone;
    Job->FittedFrom = FittedFrom;
    Job->Payload = Payload;
    FLayoutSpec& Spec = Job->Spec;
    TArray<FAsked>& Asked = Job->Asked;
    TArray<AActor*>& Obstacles = Job->Obstacles;
    TArray<FBriefRule>& Brief = Job->Brief;
    const auto Fail = [&](const FString& Why, const FString& Code) {
        Bridge.SendAutomationError(Socket, RequestId, Why + FittedNote(FittedFrom), Code);
        return true;
    };
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    if (!World) return Fail(TEXT("No level is open to furnish."), TEXT("NO_WORLD"));
    FString Why;
    if (!ReadRoom(World, Payload, Spec.Room, Why) || !ReadItems(World, Payload, Spec.Room, Asked, Spec.Items, Spec.Hint, Why) || !ReadBrief(Payload, Brief, Why)) return Fail(Why, TEXT("INVALID_ARGUMENT"));
    for (const FString& Name : McpGetStringListField(Payload, TEXT("obstacles"), TEXT("")))
    {
        AActor* Actor = FindActorByNameInWorldForMcp(World, Name, true);
        if (!Actor) return Fail(FString::Printf(TEXT("obstacles names no actor '%s'."), *Name), TEXT("ACTOR_NOT_FOUND"));
        Obstacles.Add(Actor);
        Spec.Obstacles.Add(PieceOf(*Actor).Foot);
    }
    const auto IndexOf = [&Asked](const FString& Name) { return Asked.IndexOfByPredicate([&](const FAsked& One) { return One.Name == Name; }); };
    // Relations among the items: near and facing between floor pieces are the layout's; any touching a piece that stands
    // on another are annealed with it.
    TArray<FString>& Texts = Job->Texts;
    Texts = McpGetStringListField(Payload, TEXT("relations"), TEXT(""));
    TArray<McpArrange::FGoal>& Goals = Job->Goals;
    for (const FString& Text : Texts)
    {
        TArray<FString> Words;
        Text.ParseIntoArrayWS(Words);
        const int32 A = Words.Num() >= 3 ? IndexOf(Words[0]) : INDEX_NONE, B = Words.Num() >= 3 ? IndexOf(Words[2]) : INDEX_NONE;
        const FString Kind = Words.Num() >= 3 ? Words[1] : FString();
        const bool bWithin = Words.Num() >= 5 && Words[3] == TEXT("within");
        const double Within = bWithin ? FCString::Atod(*Words[4]) : 100.0; // facing: degrees off its front, 45 unless given
        if (A == INDEX_NONE || B == INDEX_NONE || A == B || (Kind != TEXT("near") && Kind != TEXT("facing")) || (Kind == TEXT("facing") && bWithin && !(Within >= 1.0 && Within <= 90.0)) ||
            (Kind == TEXT("near") && !(Within > 0.0 && Within <= MaxNearCm)))
        {
            return Fail(FString::Printf(TEXT("relations '%s' is no relation between two items: write A facing B (within 1-90 degrees, 45 unless given) or A near B within 80 (more than 0, at most %.0f cm; a piece on another takes on in its item)."), *Text, MaxNearCm), TEXT("INVALID_ARGUMENT"));
        }
        if (Asked[A].Floor != INDEX_NONE && Asked[B].Floor != INDEX_NONE) Spec.Relations.Add({Asked[A].Floor, Asked[B].Floor, Kind, Within, Kind == TEXT("facing") && bWithin ? Within : 45.0, Text});
        else Goals.Add({A, B, Kind, Within});
    }
    for (int32 Index = 0; Index < Asked.Num(); ++Index)
    {
        if (!Asked[Index].On.IsEmpty())
        {
            Goals.Add({Index, IndexOf(Asked[Index].On), TEXT("on"), 0.0});
            Texts.Add(Asked[Index].Name + TEXT(" on ") + Asked[Index].On);
        }
    }
    if (!WholeIn(Payload, TEXT("seed"), 1.0, MIN_int32, MAX_int32, Spec.Seed, Why) || !WholeIn(Payload, TEXT("navRounds"), 6.0, 0.0, 12.0, Job->Rounds, Why) ||
        !WholeIn(Payload, TEXT("corrections"), 3.0, 0.0, 5.0, Job->Count, Why))
    {
        return Fail(Why, TEXT("INVALID_ARGUMENT"));
    }
    Spec.BudgetSeconds = FMath::Clamp(GetJsonNumberField(Payload, TEXT("budgetSeconds"), 20.0), 0.5, 30.0);
    Job->CorrectionSeconds = FMath::Clamp(GetJsonNumberField(Payload, TEXT("correctionSeconds"), FMath::Min(60.0, 3.0 * Spec.BudgetSeconds)), 1.0, 120.0);
    Job->AskedWalkway = FMath::Clamp(GetJsonNumberField(Payload, TEXT("walkwayCm"), 60.0), 20.0, 300.0);
    Job->bDry = GetJsonBoolField(Payload, TEXT("dryRun"), false);
    Job->bFit = GetJsonStringField(Payload, TEXT("navCells"), TEXT("keep")) == TEXT("fit") && !Job->bDry;
    Job->Checked = RulesOf(Payload);
    Job->World = World;
    // The pieces are laid in the level's current level, so a caller held to paths outside it is refused before any work.
    if (!Job->bDry && !McpCapabilityPrincipal::ActiveRequestPermitsObject(World->GetCurrentLevel()))
    {
        return Fail(TEXT("The level the pieces would be laid in is outside this caller's paths; nothing was laid."), TEXT("PATH_NOT_PERMITTED"));
    }
    // The user's brief, apart from the rules checked: pinned once the whole call is read, so a refused call pins nothing.
    const TArray<FBriefRule> Given = MoveTemp(Brief);
    if (!PinBrief(World, Spec.Room, Payload, Given, Brief, Why)) return Fail(Why, TEXT("INVALID_ARGUMENT"));
    // The deadline, as every stage may take it: the solve, the finer nav cells (two solves), the solve on fitted cells,
    // the corrections, the anneal of what stands on another, the brief's proofs, and the nav mesh builds past the solves.
    const double B = Spec.BudgetSeconds;
    Job->Deadline = Job->Start + 3.0 * B + (Job->bFit ? B : 0.0) + (Job->Count > 0 ? Job->CorrectionSeconds : 0.0) + (Asked.Num() > Spec.Items.Num() ? 3.0 : 0.0) +
                    (Brief.Num() > 0 ? 20.0 : 0.0) + (Job->Rounds > 0 ? NavAllowanceSeconds : 0.0);
    // What the worker's hops reach is held from collection until the call is laid.
    Job->Keep = MakeUnique<TArray<TStrongObjectPtr<UObject>>>();
    for (const FAsked& One : Asked)
    {
        if (One.Mesh) Job->Keep->Emplace(One.Mesh);
        if (One.Actor) Job->Keep->Emplace(One.Actor);
    }
    for (AActor* Actor : Obstacles) Job->Keep->Emplace(Actor);
    Job->Snapshot = SnapshotOf(*Job);
    Job->PrepareMs = (FPlatformTime::Seconds() - Job->Start) * 1000.0;
    Job->Meter.HardEnd = Job->Deadline;
    SolveAndCommit(Bridge, RequestId, Socket, Job);
    return true;
}

void SolveJob(FCompileJob& Job)
{
    const auto Left = [&Job](double Cap) { return FMath::Max(0.0, FMath::Min(Cap, Job.Deadline - FPlatformTime::Seconds())); };
    FLayoutSpec& Spec = Job.Spec;
    const double B = Spec.BudgetSeconds;
    if (!Job.bFitAsked)
    {
        Job.Layout = SolveInEngine(Spec, Job.Asked, Job.Obstacles, Job.Rounds, Job.Nav);
        if (Job.Layout.Outcome == EOutcome::Impossible) Job.Cell = CellThatHolds(Spec, Job.AskedWalkway, FPlatformTime::Seconds() + Left(2.0 * B), Job.Walkway);
        if (Job.bFit && Job.Cell > 0.0)
        {
            // navCells "fit": laid on those cells once the level's nav mesh is set to them (FitLevel). Rebuilding it finishes
            // every asset compile still running first, so they are waited for here, off the game thread.
            McpAnytime::OnGameThreadSettled([]() {});
            return;
        }
    }
    else if (Job.bFitted)
    {
        Spec.BudgetSeconds = FMath::Max(0.5, Left(B));
        Job.Layout = SolveInEngine(Spec, Job.Asked, Job.Obstacles, Job.Rounds, Job.Nav);
    }
    if (Job.Layout.Outcome != EOutcome::Error)
    {
        // Each brief rule entailed by the rules this call checks (on the model of the room laid, when there is one), or named.
        Job.Checks = Entail(Job.Brief, Job.Checked, Job.Layout.Outcome == EOutcome::Layout ? &Spec : nullptr, &Job.Asked, Left(20.0));
    }
    // The nearest rooms that hold: the cheapest minimal loosenings, each laid and walked on the nav mesh.
    if (Job.Layout.Outcome == EOutcome::Impossible && Job.Count > 0)
    {
        Job.Found = Correct(Spec, Job.Asked, Job.Obstacles, Job.Rounds, Job.Count, Left(Job.CorrectionSeconds), &Job.Tried);
    }
    if (Job.Layout.Outcome == EOutcome::Layout) Job.SettleSteps = Settle(Job, FMath::Max(0.05, Left(3.0)));
    Job.SolvedAt = FPlatformTime::Seconds();
}

bool HandleCompileInterior(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    return StartCompile(Bridge, RequestId, Payload, Socket, 0);
}
} // namespace McpInterior
