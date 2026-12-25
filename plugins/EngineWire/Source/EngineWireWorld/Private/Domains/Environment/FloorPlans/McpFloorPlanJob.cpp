// Copyright (c) 2025 EngineWire Contributors
//
// compile_floor_plan off the game thread (McpAnytime.h): the level's agent and the piece mesh are read on the game
// thread; the room program laid by CP-SAT, the plan read, its openings and stairs placed and the shell proved walked
// (each probe world built in a hop back to the game thread) on a worker; the shell built and the reply sent on the game
// thread (CommitPlan, McpFloorPlanCompile.cpp), or the call read and planned again when the level's agent changed
// meanwhile, at most twice.

#include "Domains/Environment/FloorPlans/McpFloorPlan.h"

#include "Domains/Environment/FloorPlans/McpFloorPlanProgram.h"
#include "Domains/Navigation/McpNavProbe.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Engine/Level.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "HAL/PlatformTime.h"

namespace McpFloorPlan
{
namespace
{
// Times the level's agent may change under a call before it is refused.
constexpr int32 MaxRedone = 2;

// The door and flight widths the level's agent passes: a door given no width is as wide as the agent passes wherever it
// falls on the nav mesh's cells; a flight also loses a cell at its open side, where Recast drops the ledge.
void Passes(UWorld* World, double& OutPassage, double& OutDoor, double& OutFlight)
{
    const McpNavProbe::FAgent Agent = McpNavProbe::LevelAgent(World);
    OutPassage = McpNavProbe::PassableGap(Agent);
    OutDoor = FMath::CeilToDouble(OutPassage / 10.0) * 10.0;
    OutFlight = FMath::CeilToDouble((OutPassage + 2.0 * Agent.CellSize) / 10.0) * 10.0;
}

bool StartPlan(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket, int32 Redone);

// The shell goes into the editor's current level: false, the refusal sent, when that lies outside the caller's paths.
bool MayBuild(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FMcpBridgeWebSocket>& Socket, const UWorld& World, const TSharedPtr<FJsonObject>& Payload)
{
    if (GetJsonBoolField(Payload, TEXT("dryRun"), false) || McpCapabilityPrincipal::ActiveRequestPermitsObject(World.GetCurrentLevel())) return true;
    Bridge.SendAutomationError(Socket, RequestId, TEXT("The level the shell would be built in is outside this caller's paths; nothing was built."), TEXT("PATH_NOT_PERMITTED"));
    return false;
}

// The shell built (CommitPlan), or the call read and planned again when the level, or the agent its doors and flights
// were sized for, changed while it was planned.
void Commit(UEngineWireSubsystem& Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, FPlanJob& Job)
{
    UWorld* Now = McpHandlerUtils::GetEditorWorld();
    double Passage = 0.0, Door = 0.0, Flight = 0.0;
    UWorld* Read = Job.World.Get();
    if (Now == Read && Now) Passes(Now, Passage, Door, Flight);
    if (!Now || Now != Read || !Job.Level.IsValid() || Job.Level.Get() != Now->GetCurrentLevel()) {
        Bridge.SendAutomationError(Socket, RequestId, TEXT("The target level changed; no replacement was applied."), TEXT("CONFLICT"));
        return;
    }
    if (Passage != Job.Passage || Door != Job.Door || Flight != Job.Flight)
    {
        if (Now && Job.Redone < MaxRedone)
        {
            StartPlan(Bridge, RequestId, Job.Payload, Socket, Job.Redone + 1);
            return;
        }
        Bridge.SendAutomationError(Socket, RequestId, Now ? FString::Printf(TEXT("The level or its navigation agent changed while the plan was laid, %d times running: call again once it is still."), Job.Redone + 1)
                                                          : FString(TEXT("The level was closed while the plan was laid.")), TEXT("CONFLICT"));
        return;
    }
    // Asked again as built: the editor's current level may have changed while the plan was laid.
    if (!Job.Code.IsEmpty()) Bridge.SendAutomationError(Socket, RequestId, Job.Why, Job.Code);
    else if (MayBuild(Bridge, RequestId, Socket, *Now, Job.Payload)) CommitPlan(Bridge, RequestId, Socket, Job);
}

bool StartPlan(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket, int32 Redone)
{
    const TSharedRef<FPlanJob, ESPMode::ThreadSafe> Job = MakeShared<FPlanJob, ESPMode::ThreadSafe>();
    Job->Began = FPlatformTime::Seconds();
    Job->World = McpHandlerUtils::GetEditorWorld();
    if (!Job->World.IsValid())
    {
        Bridge.SendAutomationError(Socket, RequestId, TEXT("No level is open to build in."), TEXT("NO_WORLD"));
        return true;
    }
    if (!MayBuild(Bridge, RequestId, Socket, *Job->World, Payload)) return true;
    const FString MeshPath = GetJsonStringField(Payload, TEXT("meshPath"), TEXT("/Engine/BasicShapes/Cube.Cube"));
    Job->Mesh = Cast<UStaticMesh>(McpLoadAsset(MeshPath));
    if (!Job->Mesh)
    {
        Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("meshPath '%s' is not a static mesh."), *MeshPath), TEXT("MESH_NOT_FOUND"));
        return true;
    }
    Job->Level = Job->World->GetCurrentLevel();
    Job->Payload = Payload;
    Job->Redone = Redone;
    Passes(Job->World.Get(), Job->Passage, Job->Door, Job->Flight);
    Job->Keep = MakeUnique<TArray<TStrongObjectPtr<UObject>>>();
    Job->Keep->Emplace(Job->Mesh);
    Job->ReadMs = (FPlatformTime::Seconds() - Job->Began) * 1000.0;
    const TWeakObjectPtr<UEngineWireSubsystem> WeakBridge(&Bridge);
    McpAnytime::Launch(
        Job->Meter, {RequestId, TEXT("build_environment compile_floor_plan")}, [Job]() { SolvePlan(*Job); Job->SolvedAt = FPlatformTime::Seconds(); },
        [Job, WeakBridge, RequestId, Socket]() {
            if (UEngineWireSubsystem* Owner = WeakBridge.Get()) Commit(*Owner, RequestId, Socket, *Job);
            Job->Keep.Reset();
        });
    return true;
}
} // namespace

void SolvePlan(FPlanJob& Job)
{
    const auto Fail = [&Job](const FString& Why, const FString& Code) {
        Job.Why = Why;
        Job.Code = Code;
    };
    // A room program is first laid by CP-SAT into the rooms, openings and stairs of a plan.
    Job.Stated = Job.Payload;
    FString Why, Code;
    if (Job.Payload->HasField(TEXT("program")) && !LayProgram(Job.Payload, Job.Door, Job.Flight, Job.Stated, Job.Layout, Why, Code)) return Fail(Why, Code);
    FPlan& Plan = Job.Plan;
    if (!ReadPlan(Job.Stated, Plan, Why, Code)) return Fail(Why, Code);
    Plan.Passage = Job.Passage;
    for (FOpening& O : Plan.Openings)
    {
        if (O.bAgentWidth) O.Width = FMath::Max(O.Width, Job.Door);
    }
    for (FStair& S : Plan.Stairs)
    {
        if (S.bAgentWidth) S.Width = FMath::Max(S.Width, Job.Flight);
    }
    if (!PlaceOpenings(Plan, Why)) return Fail(Why, TEXT("OPENING_DOES_NOT_FIT"));
    if (!PlaceStairs(Plan, Why)) return Fail(Why, TEXT("STAIRS_DO_NOT_FIT"));
    const auto Lay = [](const FPlan& P) { TArray<FPiece> Out; LaySlabs(P, Out); LayWalls(P, Out); LayStairs(P, Out); return Out; };
    // The proof on the shell as it will be laid, its probe world built on the game thread once the editor's asset compiles
    // are done (OnGameThreadSettled).
    const auto Proved = [&Job](const FPlan& P, const TArray<FPiece>& Pieces) {
        FReachProof Proof;
        bool bLevel = false;
        if (!McpAnytime::OnGameThreadSettled([&]() {
                UWorld* World = Job.World.Get();
                bLevel = World && McpHandlerUtils::GetEditorWorld() == World; // the level read is still open
                if (bLevel) Proof = Prove(World, P, Pieces, *Job.Mesh);
            }) || !bLevel)
        {
            Proof.Reached.Init(false, P.Rooms.Num());
            Proof.Why = TEXT("the level was closed, or the editor is closing, while the shell was proved");
        }
        return Proof;
    };
    Job.Pieces = Lay(Plan);
    Job.Reach = Proved(Plan, Job.Pieces);
    // stepRiseCm is the steepest a step may be; Recast's ledge filter can still refuse a riser under the agent's step
    // height. While a room stays unreached and a flight has steps, each flight takes one more, lower step and the shell
    // is proved again, so long as the longer flights still fit their rooms.
    Job.AskedRise = Plan.StepRise;
    for (int32 Round = 0; Round < 4 && Job.Reach.Why.IsEmpty() && Job.Reach.Reached.Contains(false); ++Round)
    {
        double Rise = 0.0;
        for (const FStair& S : Plan.Stairs)
        {
            if (S.bRamp) continue;
            const double H = Plan.Heights[Plan.Rooms[S.From].Storey];
            Rise = FMath::Max(Rise, H / (FMath::CeilToDouble(H / Plan.StepRise - 1e-6) + 1.0));
        }
        if (Rise < 10.0) break;
        FPlan Lower = Plan;
        Lower.StepRise = Rise + 1e-3;
        FString Unused;
        if (!PlaceStairs(Lower, Unused)) break;
        TArray<FPiece> Again = Lay(Lower);
        FReachProof Proof = Proved(Lower, Again);
        if (!Proof.Why.IsEmpty()) break;
        Plan = MoveTemp(Lower);
        Job.Pieces = MoveTemp(Again);
        Job.Reach = MoveTemp(Proof);
    }
}

bool HandleCompileFloorPlan(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    return StartPlan(Bridge, RequestId, Payload, Socket, 0);
}
} // namespace McpFloorPlan
