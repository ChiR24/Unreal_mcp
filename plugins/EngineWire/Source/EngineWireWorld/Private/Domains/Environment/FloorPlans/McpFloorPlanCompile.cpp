// Copyright (c) 2025 EngineWire Contributors
//
// build_environment compile_floor_plan (McpFloorPlan.h): the plan read, its openings and stairs placed, the shell laid
// as boxes, each box a static mesh actor labelled by its kind's pattern in one undo step (a shell compiled before under
// the same name is replaced), and the proof: no box sharing volume with another, every room walked to on the nav mesh
// of the level's own agent, and the level's own navigation covering the shell and stacking its layers.

#include "Domains/Environment/FloorPlans/McpFloorPlan.h"
#include "Domains/Environment/FloorPlans/McpFloorPlanProgram.h"

#include "Components/StaticMeshComponent.h"
#include "Domains/Navigation/McpNavProbe.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include "HAL/PlatformTime.h"

namespace McpFloorPlan
{
namespace
{
const TCHAR* const KindNames[] = {TEXT("floor"), TEXT("wall"), TEXT("ceiling"), TEXT("roof"), TEXT("stairs")};
const TCHAR* const Defaults[] = {TEXT("{name}_Floor{n:03}"), TEXT("{name}_Wall{n:03}"), TEXT("{name}_Ceiling{n:03}"), TEXT("{name}_Roof{n:03}"), TEXT("{name}_Stairs{n:03}")};

// A label from its kind's pattern: {n} (or {n:03}, zero padded) counts the kind from 1; {room}, {storey} and {name}.
FString LabelOf(const FString& Pattern, int32 N, const FString& Room, int32 Storey, const FString& Name)
{
    FString Out = Pattern.Replace(TEXT("{room}"), *Room).Replace(TEXT("{storey}"), *FString::FromInt(Storey)).Replace(TEXT("{name}"), *Name);
    for (int32 Width = 1; Width <= 6; ++Width)
    {
        FString Padded = FString::FromInt(N);
        while (Padded.Len() < Width) Padded = TEXT("0") + Padded;
        Out = Out.Replace(*FString::Printf(TEXT("{n:%02d}"), Width), *Padded).Replace(*FString::Printf(TEXT("{n:%d}"), Width), *Padded);
    }
    return Out.Replace(TEXT("{n}"), *FString::FromInt(N));
}

TArray<TSharedPtr<FJsonValue>> Numbers(const FVector& V)
{
    return {MakeShared<FJsonValueNumber>(FMath::RoundToDouble(V.X)), MakeShared<FJsonValueNumber>(FMath::RoundToDouble(V.Y)), MakeShared<FJsonValueNumber>(FMath::RoundToDouble(V.Z))};
}
} // namespace

bool HandleCompileFloorPlan(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const double Began = FPlatformTime::Seconds();
    const auto Fail = [&](const FString& Why, const FString& Code) {
        Bridge.SendAutomationError(Socket, RequestId, Why, Code);
        return true;
    };
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    if (!World) return Fail(TEXT("No level is open to build in."), TEXT("NO_WORLD"));
    // A door given no width is as wide as the level's agent passes wherever it falls on the nav mesh's cells; a flight
    // also loses a cell at its open side, where Recast drops the ledge. Each room stays joined by that passage.
    const McpNavProbe::FAgent Agent = McpNavProbe::LevelAgent(World);
    const double Passage = McpNavProbe::PassableGap(Agent);
    const double Door = FMath::CeilToDouble(Passage / 10.0) * 10.0, Flight = FMath::CeilToDouble((Passage + 2.0 * Agent.CellSize) / 10.0) * 10.0;
    // A room program is first laid by CP-SAT into the rooms, openings and stairs of a plan.
    FString Why, Code;
    TSharedPtr<FJsonObject> Stated = Payload, Layout;
    if (Payload->HasField(TEXT("program")) && !LayProgram(Payload, Door, Flight, Stated, Layout, Why, Code)) return Fail(Why, Code);
    FPlan Plan;
    if (!ReadPlan(Stated, Plan, Why, Code)) return Fail(Why, Code);
    Plan.Passage = Passage;
    const FString MeshPath = GetJsonStringField(Payload, TEXT("meshPath"), TEXT("/Engine/BasicShapes/Cube.Cube"));
    UStaticMesh* Mesh = Cast<UStaticMesh>(McpLoadAsset(MeshPath));
    if (!Mesh) return Fail(FString::Printf(TEXT("meshPath '%s' is not a static mesh."), *MeshPath), TEXT("MESH_NOT_FOUND"));
    for (FOpening& O : Plan.Openings)
    {
        if (O.bAgentWidth) O.Width = FMath::Max(O.Width, Door);
    }
    for (FStair& S : Plan.Stairs)
    {
        if (S.bAgentWidth) S.Width = FMath::Max(S.Width, Flight);
    }
    if (!PlaceOpenings(Plan, Why)) return Fail(Why, TEXT("OPENING_DOES_NOT_FIT"));
    if (!PlaceStairs(Plan, Why)) return Fail(Why, TEXT("STAIRS_DO_NOT_FIT"));
    const auto Lay = [](const FPlan& P) { TArray<FPiece> Out; LaySlabs(P, Out); LayWalls(P, Out); LayStairs(P, Out); return Out; };
    TArray<FPiece> Pieces = Lay(Plan);
    // The proof on the shell as it will be laid: no box sharing volume, every room walked to on a nav mesh of its own.
    FReachProof Reach = Prove(World, Plan, Pieces, *Mesh);
    // stepRiseCm is the steepest a step may be; Recast's ledge filter can still refuse a riser under the agent's step
    // height. While a room stays unreached and a flight has steps, each flight takes one more, lower step and the shell
    // is proved again, so long as the longer flights still fit their rooms.
    const double AskedRise = Plan.StepRise;
    for (int32 Round = 0; Round < 4 && Reach.Why.IsEmpty() && Reach.Reached.Contains(false); ++Round)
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
        FReachProof Proof = Prove(World, Lower, Again, *Mesh);
        if (!Proof.Why.IsEmpty()) break;
        Plan = MoveTemp(Lower);
        Pieces = MoveTemp(Again);
        Reach = MoveTemp(Proof);
    }
    const FString Name = GetJsonStringField(Payload, TEXT("name"), TEXT("FloorPlan"));
    const TSharedPtr<FJsonObject>* Labels = nullptr;
    Payload->TryGetObjectField(TEXT("labels"), Labels);
    int32 Counts[5] = {0, 0, 0, 0, 0};
    for (FPiece& P : Pieces)
    {
        const int32 Kind = static_cast<int32>(P.Kind);
        FString Pattern = Defaults[Kind];
        if (Labels) (*Labels)->TryGetStringField(KindNames[Kind], Pattern);
        P.Label = LabelOf(Pattern, ++Counts[Kind], P.Room != INDEX_NONE ? Plan.Rooms[P.Room].Name : FString(), P.Storey, Name);
    }
    const bool bDry = GetJsonBoolField(Payload, TEXT("dryRun"), false);
    const FName Tag(*(TEXT("mcp.floorplan:") + Name));
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    TArray<FString> Spawned;
    const TArray<FIntPoint> Shared = Overlapping(Pieces);
    const bool bNav = GetJsonBoolField(Payload, TEXT("navigation"), true);
    FLevelNav LevelNav;
    // With solid, the shell is first built and checked unwritten, so one Manifold cannot make solid is refused whole.
    const bool bSolid = GetJsonBoolField(Payload, TEXT("solid"), false);
    const FString Folder = TEXT("Buildings/") + Name, AssetFolder = GetJsonStringField(Payload, TEXT("solidPath"), TEXT("/Game/Buildings/") + Name);
    FSolid Solid = bSolid ? LaySolid(World, Plan, Pieces, *Mesh, {false, Name, Folder, AssetFolder, Tag}, Spawned) : FSolid();
    if (bSolid && (!Solid.bOk || (!Solid.bHolds && !bDry))) return Fail(FString::Printf(TEXT("The shell cannot be made solid: %s."), *Solid.Why), Solid.bUnavailable ? TEXT("SOLID_UNAVAILABLE") : TEXT("SOLID_FAILED"));
    if (!bDry)
    {
        FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Compile Floor Plan")), EMcpMutationDurability::EditorStateOnly, TArray<UObject*>());
        // The old pieces go only once the new ones stand: a solid whose write or spawn failed left the level with neither.
        TArray<AActor*> Old;
        for (TActorIterator<AActor> It(World); It; ++It)
        {
            if (It->Tags.Contains(Tag)) Old.Add(*It);
        }
        if (bSolid)
        {
            Solid = LaySolid(World, Plan, Pieces, *Mesh, {true, Name, Folder, AssetFolder, Tag}, Spawned);
            if (!Solid.bOk) return Fail(FString::Printf(TEXT("The solid shell was not written, and the level is unchanged: %s."), *Solid.Why), TEXT("SOLID_FAILED"));
        }
        else LayBoxes(World, Pieces, *Mesh, Folder, Tag, Spawned);
        for (AActor* Actor : Old) World->EditorDestroyActor(Actor, true);
        // The level's own navigation made to cover the shell and stack its layers, so what the proof walks is what the
        // level builds (with navigation false only checked).
        LevelNav = FitLevelNav(World, Pieces, Reach, Name, Tag, bNav);
        if (LevelNav.bBoundsAdded) Spawned.Add(LevelNav.Bounds);
        Transaction.DescribeInto(Result);
    }
    else
    {
        LevelNav = FitLevelNav(World, Pieces, Reach, Name, Tag, false);
    }
    TArray<TSharedPtr<FJsonValue>> Rows, Rooms, Overlaps, Stairs;
    for (const FPiece& P : Pieces)
    {
        const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("label"), P.Label);
        Row->SetStringField(TEXT("kind"), KindNames[static_cast<int32>(P.Kind)]);
        Row->SetNumberField(TEXT("storey"), P.Storey);
        if (P.Room != INDEX_NONE) Row->SetStringField(TEXT("room"), Plan.Rooms[P.Room].Name);
        Row->SetArrayField(TEXT("center"), Numbers(P.Center));
        Row->SetArrayField(TEXT("size"), Numbers(P.Size));
        if (P.PitchDeg != 0.0) Row->SetNumberField(TEXT("pitchDeg"), FMath::RoundToDouble(P.PitchDeg * 10.0) / 10.0);
        Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    int32 Reached = 0;
    for (int32 R = 0; R < Plan.Rooms.Num(); ++R)
    {
        const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("room"), Plan.Rooms[R].Name);
        Row->SetNumberField(TEXT("storey"), Plan.Rooms[R].Storey);
        Row->SetBoolField(TEXT("reached"), Reach.Reached[R]);
        Reached += Reach.Reached[R] ? 1 : 0;
        Rooms.Add(MakeShared<FJsonValueObject>(Row));
    }
    for (const FIntPoint& Pair : Shared)
    {
        Overlaps.Add(MakeShared<FJsonValueString>(Pieces[Pair.X].Label + TEXT(" / ") + Pieces[Pair.Y].Label));
        if (Overlaps.Num() >= 20) break;
    }
    for (const FStair& S : Plan.Stairs)
    {
        const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("from"), Plan.Rooms[S.From].Name);
        Row->SetStringField(TEXT("to"), Plan.Rooms[S.To].Name);
        Row->SetStringField(TEXT("kind"), S.bRamp ? TEXT("ramp") : TEXT("stairs"));
        Row->SetArrayField(TEXT("at"), Numbers(FVector(FVector2D(Plan.Origin) + S.At, Plan.Elevation(Plan.Rooms[S.From].Storey))));
        Row->SetStringField(TEXT("direction"), S.Dir == 0 ? TEXT("+X") : S.Dir == 1 ? TEXT("-X") : S.Dir == 2 ? TEXT("+Y") : TEXT("-Y"));
        Row->SetNumberField(TEXT("lengthCm"), FMath::RoundToDouble(S.Length));
        if (!S.bRamp)
        {
            const int32 Steps = FMath::Max(1, FMath::RoundToInt(S.Length / Plan.Tread));
            Row->SetNumberField(TEXT("steps"), Steps);
            Row->SetNumberField(TEXT("riserCm"), FMath::RoundToDouble(Plan.Heights[Plan.Rooms[S.From].Storey] / Steps * 10.0) / 10.0);
            if (Plan.StepRise < AskedRise) Row->SetNumberField(TEXT("riserLoweredFromCm"), AskedRise);
        }
        Stairs.Add(MakeShared<FJsonValueObject>(Row));
    }
    const TSharedPtr<FJsonObject> Proof = MakeShared<FJsonObject>();
    const TSharedPtr<FJsonObject> Rules = MakeShared<FJsonObject>();
    const auto Rule = [&](const TCHAR* Key, int32 Checked, int32 Failed) {
        const TSharedPtr<FJsonObject> R = MakeShared<FJsonObject>();
        R->SetNumberField(TEXT("checked"), Checked);
        R->SetNumberField(TEXT("failed"), Failed);
        Rules->SetObjectField(Key, R);
    };
    Rule(TEXT("no_overlap"), Pieces.Num(), Shared.Num());
    Rule(TEXT("reach"), Reach.Why.IsEmpty() ? Plan.Rooms.Num() : 0, Reach.Why.IsEmpty() ? Plan.Rooms.Num() - Reached : 0);
    // A dry run lays nothing, so the level's navigation is reported, not judged.
    const bool bJudgeNav = !bDry && Reach.Why.IsEmpty();
    Rule(TEXT("level_navigation"), bJudgeNav ? 1 : 0, bJudgeNav && !LevelNav.bHolds ? 1 : 0);
    const int32 SolidFailed = bSolid && !Solid.bHolds ? 1 : 0;
    Rule(TEXT("solid"), bSolid ? 1 : 0, SolidFailed);
    if (bSolid) Result->SetObjectField(TEXT("solid"), SolidJson(Solid));
    const TSharedPtr<FJsonObject> Navigation = MakeShared<FJsonObject>();
    Navigation->SetNumberField(TEXT("layersPerTile"), LevelNav.Layers);
    Navigation->SetNumberField(TEXT("mostLayersInATile"), Reach.Layers);
    Navigation->SetBoolField(TEXT("holds"), LevelNav.bHolds);
    if (!LevelNav.Bounds.IsEmpty()) Navigation->SetStringField(TEXT("boundsVolume"), LevelNav.Bounds);
    Navigation->SetBoolField(TEXT("boundsAdded"), LevelNav.bBoundsAdded);
    Navigation->SetArrayField(TEXT("navMeshes"), LevelNav.Meshes);
    if (!LevelNav.Why.IsEmpty()) Navigation->SetStringField(TEXT("why"), LevelNav.Why);
    Result->SetObjectField(TEXT("navigation"), Navigation);
    Proof->SetObjectField(TEXT("rules"), Rules);
    Proof->SetArrayField(TEXT("rooms"), Rooms);
    Proof->SetArrayField(TEXT("overlaps"), Overlaps);
    Proof->SetBoolField(TEXT("fromOuterDoors"), Reach.bFromDoors);
    Proof->SetNumberField(TEXT("agentRadius"), Reach.AgentRadius);
    TArray<TSharedPtr<FJsonValue>> Narrow;
    for (const int32 Index : Reach.Narrow) Narrow.Add(MakeShared<FJsonValueNumber>(Index));
    Proof->SetArrayField(TEXT("narrowOpenings"), Narrow);
    if (!Reach.Why.IsEmpty()) Proof->SetStringField(TEXT("why"), Reach.Why);
    const FString Verdict = !Reach.Why.IsEmpty() ? TEXT("inconclusive") : Shared.Num() == 0 && SolidFailed == 0 && Reached == Plan.Rooms.Num() && (!bJudgeNav || LevelNav.bHolds) ? TEXT("pass") : TEXT("fail");
    Proof->SetStringField(TEXT("verdict"), Verdict);
    Result->SetObjectField(TEXT("proof"), Proof);
    Result->SetStringField(TEXT("verdict"), Verdict);
    Result->SetArrayField(TEXT("pieces"), Rows);
    Result->SetArrayField(TEXT("stairs"), Stairs);
    if (Layout.IsValid())
    {
        // The plan the program was laid into, so it can be built again or edited by hand as storeys.
        const TSharedPtr<FJsonObject> Laid = MakeShared<FJsonObject>();
        for (const TCHAR* Field : {TEXT("storeys"), TEXT("openings"), TEXT("stairs")}) Laid->SetField(Field, Stated->TryGetField(Field));
        Layout->SetObjectField(TEXT("plan"), Laid);
        Result->SetObjectField(TEXT("layout"), Layout);
    }
    const TSharedPtr<FJsonObject> Count = MakeShared<FJsonObject>();
    for (int32 Kind = 0; Kind < 5; ++Kind) Count->SetNumberField(KindNames[Kind], Counts[Kind]);
    Result->SetObjectField(TEXT("counts"), Count);
    if (!bDry) Result->SetArrayField(TEXT("affectedActors"), McpHandlerUtils::ToJsonStringArray(Spawned));
    Result->SetNumberField(TEXT("seconds"), FMath::RoundToDouble((FPlatformTime::Seconds() - Began) * 100.0) / 100.0);
    Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("%s %d piece(s) for %d room(s) on %d storey(s); %d of %d room(s) walked to; proof %s."),
                                  bDry ? TEXT("Planned") : TEXT("Built"), Pieces.Num(), Plan.Rooms.Num(), Plan.Heights.Num(), Reached, Plan.Rooms.Num(), *Verdict), Result);
    return true;
}
} // namespace McpFloorPlan
