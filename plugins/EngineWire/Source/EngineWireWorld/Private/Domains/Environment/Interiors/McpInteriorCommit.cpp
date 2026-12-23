// Copyright (c) 2025 EngineWire Contributors
//
// compile_interior's commit (McpInteriorJob.h), on the game thread: what the call read checked unchanged since, then the
// reply as solved, the pieces spawned or moved in one undo step, and the proof: audit_interior on what stands.

#include "Domains/Environment/Interiors/McpInteriorJob.h"

#include "Components/StaticMeshComponent.h"
#include "Domains/ControlActor/Placement/McpPlacementMount.h"
#include "Domains/ControlActor/Placement/Room/McpWalkFix.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include "HAL/PlatformTime.h"

namespace McpInterior
{
namespace
{
const FName InteriorTag(TEXT("mcp.interior"));
// Times the room may change under a call before it is refused.
constexpr int32 MaxRedone = 2;

// timing: the deadline fixed when the call was read, the seconds it took, and the game thread's share.
void TimingReply(FJsonObject& Result, const FCompileJob& Job, double Committing)
{
    const auto Ms = [](double Value) { return FMath::RoundToDouble(Value * 10.0) / 10.0; };
    const TSharedPtr<FJsonObject> Timing = MakeShared<FJsonObject>(), Game = MakeShared<FJsonObject>();
    Timing->SetNumberField(TEXT("deadlineSeconds"), Ms(Job.Deadline - Job.Start));
    Timing->SetNumberField(TEXT("solveSeconds"), Ms(Job.SolvedAt - Job.Start));
    Timing->SetNumberField(TEXT("seconds"), Ms(FPlatformTime::Seconds() - Job.Start));
    Timing->SetNumberField(TEXT("redone"), Job.Redone);
    Game->SetNumberField(TEXT("readMs"), Ms(Job.PrepareMs));
    Game->SetNumberField(TEXT("hops"), Job.Meter.Hops);
    Game->SetNumberField(TEXT("maxHopMs"), Ms(Job.Meter.MaxMs));
    Game->SetNumberField(TEXT("hopsMs"), Ms(Job.Meter.TotalMs));
    Game->SetNumberField(TEXT("waitMs"), Ms(Job.Meter.WaitMs));
    Game->SetNumberField(TEXT("maxWaitMs"), Ms(Job.Meter.MaxWaitMs));
    Game->SetNumberField(TEXT("commitMs"), Ms((FPlatformTime::Seconds() - Committing) * 1000.0));
    Timing->SetObjectField(TEXT("gameThread"), Game);
    Result.SetObjectField(TEXT("timing"), Timing);
}

void Hash(uint32& Out, double Value) { Out = HashCombine(Out, GetTypeHash(FMath::RoundToInt64(Value * 10.0))); }

void HashActor(uint32& Out, const AActor* Actor)
{
    if (!IsValid(Actor))
    {
        Out = HashCombine(Out, 0x9E3779B9u);
        return;
    }
    const FTransform Transform = Actor->GetActorTransform();
    const FBox Box = Actor->GetComponentsBoundingBox(true);
    for (const FVector& V : {Transform.GetLocation(), Transform.GetRotation().Euler(), Transform.GetScale3D(), Box.Min, Box.Max})
    {
        Hash(Out, V.X);
        Hash(Out, V.Y);
        Hash(Out, V.Z);
    }
}
} // namespace

FString FittedNote(double FittedFrom)
{
    return FittedFrom > 0.0 ? FString::Printf(TEXT(" navCells fit set the level's nav mesh to finer cells than the %g cm it had, and it keeps them though nothing was laid: undo takes that back."), FittedFrom) : FString();
}

uint32 SnapshotOf(const FCompileJob& Job)
{
    UWorld* World = Job.World.Get();
    FRoom Room;
    FString Why;
    if (!World || World != McpHandlerUtils::GetEditorWorld() || !ReadRoom(World, Job.Payload, Room, Why)) return 0;
    // The room as read (its agent and walkway apart, which navCells fit sets on purpose), its walls where they stand,
    // and each piece and obstacle the call named.
    uint32 Out = 1;
    for (const double Value : {Room.Min.X, Room.Min.Y, Room.Max.X, Room.Max.Y, Room.FloorZ, Room.Height}) Hash(Out, Value);
    for (const FDoor& Door : Room.Doors)
    {
        for (const double Value : {Door.Center.X, Door.Center.Y, Door.Width}) Hash(Out, Value);
    }
    for (const FString& Wall : Room.Walls) HashActor(Out, FindActorByNameInWorldForMcp(World, Wall, true));
    for (const FAsked& One : Job.Asked)
    {
        if (One.Actor) HashActor(Out, One.Actor);
    }
    for (const AActor* Obstacle : Job.Obstacles) HashActor(Out, Obstacle);
    return Out;
}

void CommitJob(UEngineWireSubsystem& Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, FCompileJob& Job)
{
    const double Committing = FPlatformTime::Seconds();
    const FString Fitted = FittedNote(Job.FittedFrom); // said by every answer that lays nothing
    // The level changed what this call read while it was solved: read it and solve it again, or refuse at last.
    if (SnapshotOf(Job) != Job.Snapshot)
    {
        if (Job.Redone < MaxRedone)
        {
            StartCompile(Bridge, RequestId, Job.Payload, Socket, Job.Redone + 1, Job.FittedFrom);
            return;
        }
        Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("The room, or a piece or obstacle asked, changed while the layout was solved, %d times running: call again once the level is still."), Job.Redone + 1) + Fitted,
                                   TEXT("CONFLICT"));
        return;
    }
    UWorld* World = Job.World.Get();
    const TSharedPtr<FJsonObject>& Payload = Job.Payload;
    const FLayoutSpec& Spec = Job.Spec;
    TArray<FAsked>& Asked = Job.Asked;
    const TArray<AActor*>& Obstacles = Job.Obstacles;
    const TArray<FString>& Texts = Job.Texts;
    const FLayout& Layout = Job.Layout;
    const FNavCheck& Nav = Job.Nav;
    const TArray<FCorrection>& Found = Job.Found;
    TArray<FBriefCheck>& Checks = Job.Checks;
    const double Cell = Job.Cell, Walkway = Job.Walkway;
    const FString& FitWhy = Job.FitWhy;
    const bool bDry = Job.bDry;
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetNumberField(TEXT("solveMs"), FMath::RoundToDouble(Layout.Seconds * 1000.0));
    if (Spec.Room.Walls.Num() > 0) Result->SetArrayField(TEXT("roomInsideWalls"), McpHandlerUtils::ToJsonStringArray(Spec.Room.Walls));
    if (Spec.Room.bDoorsFromWalls)
    {
        TArray<TSharedPtr<FJsonValue>> Doors;
        for (const FDoor& Door : Spec.Room.Doors)
        {
            const TSharedPtr<FJsonObject> One = MakeShared<FJsonObject>();
            One->SetArrayField(TEXT("at"), {MakeShared<FJsonValueNumber>(Door.Center.X), MakeShared<FJsonValueNumber>(Door.Center.Y)});
            One->SetNumberField(TEXT("widthCm"), Door.Width);
            Doors.Add(MakeShared<FJsonValueObject>(One));
        }
        Result->SetArrayField(TEXT("roomDoorsFromWalls"), Doors);
    }
    if (Layout.Outcome == EOutcome::Error)
    {
        Bridge.SendAutomationError(Socket, RequestId, TEXT("The layout solver failed: ") + Layout.Why + Fitted, TEXT("SOLVER_FAILED"));
        return;
    }
    if (Layout.Outcome != EOutcome::Layout)
    {
        const bool bImpossible = Layout.Outcome == EOutcome::Impossible;
        Result->SetStringField(TEXT("outcome"), bImpossible ? TEXT("impossible") : TEXT("timeout"));
        Result->SetStringField(TEXT("verdict"), TEXT("not_run"));
        Result->SetStringField(TEXT("why"), Layout.Why);
        FString Then = FitWhy.IsEmpty() ? FString() : TEXT(" The level's nav cells could not be set: ") + FitWhy + TEXT(".");
        if (bImpossible)
        {
            TArray<FString> Said;
            for (const FString& Rule : Layout.Conflict) Said.Add(Describe(Spec, Rule));
            Result->SetArrayField(TEXT("conflict"), McpHandlerUtils::ToJsonStringArray(Said));
            Result->SetBoolField(TEXT("minimal"), Layout.bMinimal);
            // The nearest rooms that hold, as the worker found them.
            if (Job.Count > 0) CorrectionsReply(*Result, Found, Job.Tried, Asked, Payload);
            if (Found.Num() > 0) Then += FString::Printf(TEXT(" %d correction(s) hold, each laid and walked on the nav mesh; the cheapest: %s. Run its corrections[0].call to lay it."), Found.Num(), *FString::Join(Found[0].Said, TEXT("; ")));
        }
        // Impossible only for the walkway the level's nav cells make: the cell it holds on, and the call that sets it.
        if (Cell > 0.0 && !Job.bFitted)
        {
            const TSharedPtr<FJsonObject> Cells = MakeShared<FJsonObject>(), Call = MakeShared<FJsonObject>();
            Cells->SetNumberField(TEXT("levelCellCm"), Spec.Room.Agent.CellSize);
            Cells->SetNumberField(TEXT("levelWalkwayCm"), FMath::RoundToDouble(Spec.Room.WalkwayCm));
            Cells->SetNumberField(TEXT("cellCm"), Cell);
            Cells->SetNumberField(TEXT("walkwayCm"), FMath::RoundToDouble(Walkway));
            Call->SetStringField(TEXT("tool"), TEXT("manage_ai"));
            Call->SetStringField(TEXT("action"), TEXT("configure_nav_mesh_settings"));
            Call->SetNumberField(TEXT("cellSize"), Cell);
            Cells->SetObjectField(TEXT("fixCall"), Call);
            Result->SetObjectField(TEXT("navCells"), Cells);
            Then += FString::Printf(TEXT(" The level's nav mesh is built on %.0f cm cells, on which its agent needs a %.0f cm walkway; on %g cm cells it needs %.0f cm and these rules hold: run navCells.fixCall, then this call again (or call with navCells fit)."),
                                   Spec.Room.Agent.CellSize, Spec.Room.WalkwayCm, Cell, Walkway);
        }
        if (Job.FittedFrom > 0.0) Result->SetObjectField(TEXT("navmesh"), NavReply(Nav, Spec, Job.FittedFrom));
        Then += BriefReply(*Result, Checks);
        TimingReply(*Result, Job, Committing);
        Bridge.SendAutomationResponse(Socket, RequestId, true, (bImpossible ? TEXT("No such room exists: ") + Layout.Why + TEXT(".") + Then
            : FString(TEXT("No layout found in the budget, and none proved impossible: give a larger budgetSeconds or fewer rules."))) + Fitted, Result);
        return;
    }
    Result->SetBoolField(TEXT("optimal"), Layout.bOptimal);
    Result->SetNumberField(TEXT("softCostCm"), FMath::RoundToDouble(Layout.Objective));
    Result->SetNumberField(TEXT("walkCuts"), Layout.WalkCuts);
    Result->SetObjectField(TEXT("navmesh"), NavReply(Nav, Spec, Job.FittedFrom));
    const FString Folder = GetJsonStringField(Payload, TEXT("folder"), TEXT("Interior"));
    // Checked again as laid: the editor's current level may have changed while the layout was solved.
    if (!bDry && !McpCapabilityPrincipal::ActiveRequestPermitsObject(World->GetCurrentLevel()))
    {
        Bridge.SendAutomationError(Socket, RequestId, TEXT("The level the pieces would be laid in is outside this caller's paths; nothing was laid.") + Fitted, TEXT("PATH_NOT_PERMITTED"));
        return;
    }
    TArray<AActor*> Placed;
    TSet<AActor*> Front;
    TArray<TSharedPtr<FJsonValue>> Rows;
    {
        TOptional<FMcpScopedEditorTransaction> Transaction;
        if (!bDry) Transaction.Emplace(FText::FromString(TEXT("Compile Interior")), EMcpMutationDurability::EditorStateOnly, TArray<UObject*>());
        for (const FAsked& One : Asked)
        {
            AActor* Actor = One.Actor;
            if (!bDry && !Actor)
            {
                // A piece laid before under this name, in a level the caller may change, is laid again rather than doubled.
                for (TActorIterator<AStaticMeshActor> It(World); It && !Actor; ++It)
                {
                    if (It->Tags.Contains(InteriorTag) && It->GetActorLabel() == One.Name && McpCapabilityPrincipal::ActiveRequestPermitsObject(*It)) Actor = *It;
                }
                FActorSpawnParameters Params;
                Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
                AStaticMeshActor* Mesh = Actor ? Cast<AStaticMeshActor>(Actor) : World->SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(), FTransform(One.Location), Params);
                if (!Mesh) continue;
                Mesh->Modify();
                Mesh->GetStaticMeshComponent()->SetStaticMesh(One.Mesh);
                Mesh->SetActorScale3D(One.Scale);
                Mesh->SetActorLabel(One.Name);
                Mesh->SetFolderPath(FName(*Folder));
                Mesh->Tags.AddUnique(InteriorTag);
                Actor = Mesh;
            }
            if (!bDry)
            {
                Actor->Modify();
                Actor->SetActorLocationAndRotation(One.Location, FRotator(0.0, One.Yaw, 0.0), false, nullptr, ETeleportType::TeleportPhysics);
                Actor->Tags.AddUnique(InteriorTag);
                Actor->MarkPackageDirty();
                Placed.Add(Actor);
                if (One.Floor != INDEX_NONE && Spec.Items[One.Floor].bFront) Front.Add(Actor);
                // How it is used, declared on it so a later move's walk check judges it as laid (McpWalkFix.h).
                McpPlacement::DeclareAccess(*Actor, One.Floor == INDEX_NONE ? McpPlacement::EAccess::Shape
                                                    : Spec.Items[One.Floor].bFront ? McpPlacement::EAccess::Front : McpPlacement::EAccess::Side);
            }
            const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
            Row->SetStringField(TEXT("name"), One.Name);
            Row->SetArrayField(TEXT("location"), McpHandlerUtils::RoundedVectorToJsonArray(One.Location));
            Row->SetNumberField(TEXT("yaw"), FMath::RoundToDouble(One.Yaw));
            if (!One.On.IsEmpty()) Row->SetStringField(TEXT("on"), One.On);
            Rows.Add(MakeShared<FJsonValueObject>(Row));
        }
        if (Transaction.IsSet() && Placed.Num() > 0) Transaction->DescribeInto(Result);
    }
    Result->SetStringField(TEXT("outcome"), TEXT("layout"));
    Result->SetArrayField(TEXT("placed"), Rows);
    Result->SetNumberField(TEXT("settleSteps"), Job.SettleSteps);
    TArray<FString> Names;
    for (const AActor* Actor : Placed) Names.Add(Actor->GetActorLabel());
    if (!bDry) Result->SetArrayField(TEXT("affectedActors"), McpHandlerUtils::ToJsonStringArray(Names));
    // The proof: audit_interior on what stands (a dry run has nothing standing to judge).
    const TSharedPtr<FJsonObject> Proof = bDry ? nullptr : Audit(World, Spec.Room, Placed, Obstacles, Texts, Front, &Checks);
    if (Proof) Result->SetObjectField(TEXT("proof"), Proof);
    TimingReply(*Result, Job, Committing);
    const FString Verdict = Proof ? Proof->GetStringField(TEXT("verdict")) : FString(TEXT("not_run"));
    Result->SetStringField(TEXT("verdict"), Verdict);
    Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("%s %d piece(s) in the room; proof %s.%s"), bDry ? TEXT("Planned") : TEXT("Laid"),
                                  Rows.Num(), *Verdict, *BriefReply(*Result, Checks)), Result);
}
} // namespace McpInterior
