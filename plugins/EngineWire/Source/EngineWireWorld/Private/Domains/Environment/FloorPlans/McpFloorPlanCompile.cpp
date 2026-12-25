// Copyright (c) 2025 EngineWire Contributors
//
// build_environment compile_floor_plan (McpFloorPlan.h), on the game thread once the worker planned and proved it
// (McpFloorPlanJob.cpp): the shell laid as boxes, each box a static mesh actor labelled by its kind's pattern in one undo step (a shell compiled before under
// the same name is replaced), and the proof: no box sharing volume with another, every room walked to on the nav mesh
// of the level's own agent, and the level's own navigation covering the shell and stacking its layers.

#include "Domains/Environment/FloorPlans/McpFloorPlan.h"

#include "Components/StaticMeshComponent.h"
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

static bool CompleteSpawn(bool bSolid, bool bHolds, int32 Expected, int32 Made)
{
    return bSolid ? bHolds && Made == 1 : Made > 0 && Made == Expected;
}

void CommitPlan(UEngineWireSubsystem& Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, FPlanJob& Job)
{
    const double Committing = FPlatformTime::Seconds();
    UWorld* World = Job.World.Get();
    const TSharedPtr<FJsonObject>& Payload = Job.Payload;
    const TSharedPtr<FJsonObject>& Stated = Job.Stated;
    const TSharedPtr<FJsonObject>& Layout = Job.Layout;
    UStaticMesh* Mesh = Job.Mesh;
    FPlan& Plan = Job.Plan;
    TArray<FPiece>& Pieces = Job.Pieces;
    const FReachProof& Reach = Job.Reach;
    const double AskedRise = Job.AskedRise;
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
    if (bSolid && (!Solid.bOk || (!Solid.bHolds && !bDry)))
    {
        Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("The shell cannot be made solid: %s."), *Solid.Why), Solid.bUnavailable ? TEXT("SOLID_UNAVAILABLE") : TEXT("SOLID_FAILED"));
        return;
    }
    if (!bDry)
    {
        FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Compile Floor Plan")), EMcpMutationDurability::EditorStateOnly, TArray<UObject*>());
        if (!Transaction.IsRecordingUndo()) { Bridge.SendAutomationError(Socket, RequestId, Transaction.GetRefusalDetail(), Transaction.GetRefusalCode()); return; }
        // The old pieces go only once the new ones stand: a solid whose write or spawn failed left the level with neither.
        // Those in a level the caller may not change (another team's shell of the same name) are not its own to replace.
        TArray<AActor*> Old;
        for (TActorIterator<AActor> It(World); It; ++It)
        {
            if (It->GetLevel() == World->GetCurrentLevel() && It->Tags.Contains(Tag) && McpCapabilityPrincipal::ActiveRequestPermitsObject(*It)) Old.Add(*It);
        }
        if (bSolid)
        {
            Solid = LaySolid(World, Plan, Pieces, *Mesh, {true, Name, Folder, AssetFolder, Tag}, Spawned);
            if (!Solid.bOk)
            {
                Transaction.TakeBack();
                Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("Solid shell failed; the previous shell was retained: %s."), *Solid.Why), TEXT("SOLID_FAILED"));
                return;
            }
        }
        else LayBoxes(World, Pieces, *Mesh, Folder, Tag, Spawned);
        if (!CompleteSpawn(bSolid, Solid.bHolds, Pieces.Num(), Spawned.Num())) {
            Transaction.TakeBack();
            Bridge.SendAutomationError(Socket, RequestId, TEXT("Incomplete floor plan. Previous shell retained; inspect for partial spawns."), TEXT("SPAWN_FAILED"));
            return;
        }
        for (AActor* Actor : Old) {
            if (!World->EditorDestroyActor(Actor, true)) {
                Transaction.TakeBack();
                const FString Extra = Solid.Asset.IsEmpty() ? FString() : TEXT(" New mesh retained at ") + Solid.Asset;
                Bridge.SendAutomationError(Socket, RequestId, TEXT("Could not retire every old piece; inspect the level after rollback.") + Extra, TEXT("REPLACE_FAILED"));
                return;
            }
        }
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
    // Each door and window as laid: the middle of its foot in the wall's middle, and how wide it was cut (a door given
    // no width is made as wide as the level's nav agent passes), so a room can be furnished round its doors.
    TArray<TSharedPtr<FJsonValue>> Openings;
    static const TCHAR* const Sides[4] = {TEXT("+X"), TEXT("-X"), TEXT("+Y"), TEXT("-Y")};
    for (const FOpening& O : Plan.Openings)
    {
        const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("kind"), O.bWindow ? TEXT("window") : TEXT("door"));
        if (O.B != INDEX_NONE)
        {
            Row->SetArrayField(TEXT("between"), {MakeShared<FJsonValueString>(Plan.Rooms[O.A].Name), MakeShared<FJsonValueString>(Plan.Rooms[O.B].Name)});
        }
        else
        {
            Row->SetStringField(TEXT("room"), Plan.Rooms[O.A].Name);
            if (O.Side >= 0 && O.Side < 4) Row->SetStringField(TEXT("side"), Sides[O.Side]);
        }
        const FVector2D Mid = O.Axis == 0 ? FVector2D(0.5 * (O.Lo + O.Hi), O.Line) : FVector2D(O.Line, 0.5 * (O.Lo + O.Hi));
        Row->SetArrayField(TEXT("at"), Numbers(FVector(FVector2D(Plan.Origin) + Mid, Plan.Elevation(Plan.Rooms[O.A].Storey) + O.Sill)));
        Row->SetStringField(TEXT("wallAlong"), O.Axis == 0 ? TEXT("X") : TEXT("Y"));
        Row->SetNumberField(TEXT("widthCm"), FMath::RoundToDouble((O.Hi - O.Lo) * 10.0) / 10.0);
        Row->SetNumberField(TEXT("heightCm"), O.Height);
        if (O.bWindow) Row->SetNumberField(TEXT("sillCm"), O.Sill);
        if (O.bAgentWidth) Row->SetBoolField(TEXT("widthForAgent"), true);
        Openings.Add(MakeShared<FJsonValueObject>(Row));
    }
    Result->SetArrayField(TEXT("openings"), Openings);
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
    Result->SetNumberField(TEXT("seconds"), FMath::RoundToDouble((FPlatformTime::Seconds() - Job.Began) * 100.0) / 100.0);
    const auto Round = [](double Value) { return FMath::RoundToDouble(Value * 10.0) / 10.0; };
    const TSharedPtr<FJsonObject> Timing = MakeShared<FJsonObject>(), Game = MakeShared<FJsonObject>();
    Timing->SetNumberField(TEXT("solveSeconds"), Round(Job.SolvedAt - Job.Began));
    Timing->SetNumberField(TEXT("seconds"), Round(FPlatformTime::Seconds() - Job.Began));
    Timing->SetNumberField(TEXT("redone"), Job.Redone);
    Game->SetNumberField(TEXT("readMs"), Round(Job.ReadMs));
    Game->SetNumberField(TEXT("hops"), Job.Meter.Hops);
    Game->SetNumberField(TEXT("maxHopMs"), Round(Job.Meter.MaxMs));
    Game->SetNumberField(TEXT("buildMs"), Round((FPlatformTime::Seconds() - Committing) * 1000.0));
    Timing->SetObjectField(TEXT("gameThread"), Game);
    Result->SetObjectField(TEXT("timing"), Timing);
    Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("%s %d piece(s) for %d room(s) on %d storey(s); %d of %d room(s) walked to; proof %s."),
                                  bDry ? TEXT("Planned") : TEXT("Built"), Pieces.Num(), Plan.Rooms.Num(), Plan.Heights.Num(), Reached, Plan.Rooms.Num(), *Verdict), Result);
}
} // namespace McpFloorPlan

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreserveShellRetirement, "EngineWire.Preservation.ShellRetirement", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpPreserveShellRetirement::RunTest(const FString&)
{
    TestFalse(TEXT("skipped spawn retains old shell"), McpFloorPlan::CompleteSpawn(false, false, 3, 2));
    TestFalse(TEXT("a failed proof retains old solid"), McpFloorPlan::CompleteSpawn(true, false, 3, 1));
    TestTrue(TEXT("complete shell may replace"), McpFloorPlan::CompleteSpawn(false, false, 3, 3));
    return true;
}
#endif
