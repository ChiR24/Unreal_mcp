// Copyright (c) 2025 EngineWire Contributors
// compile_floor_plan's room program (McpFloorPlanProgram.h): laid by CP-SAT, and written into the plan it states.
#include "Domains/Environment/FloorPlans/McpFloorPlanProgram.h"

#include "Domains/Environment/FloorPlans/McpFloorPlan.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

namespace McpFloorPlan
{
namespace
{
TSharedPtr<FJsonObject> PlanPoint(double X, double Y)
{
    TSharedPtr<FJsonObject> P = MakeShared<FJsonObject>();
    P->SetNumberField(TEXT("x"), X);
    P->SetNumberField(TEXT("y"), Y);
    return P;
}

TSharedPtr<FJsonValue> PlanPair(const FString& A, const FString& B)
{
    return MakeShared<FJsonValueArray>(TArray<TSharedPtr<FJsonValue>>{MakeShared<FJsonValueString>(A), MakeShared<FJsonValueString>(B)});
}

// The laid program written into the plan a call states (storeys, openings, stairs) and the solver's report.
void WritePlan(const TSharedPtr<FJsonObject>& Payload, const Program::FAsk& Ask, const Program::FLaid& Laid, TSharedPtr<FJsonObject>& OutPayload, TSharedPtr<FJsonObject>& OutLayout)
{
    const auto Name = [&](int32 I) { return Ask.Rooms[I].Name; };
    OutPayload = MakeShared<FJsonObject>();
    OutPayload->Values = Payload->Values;
    OutPayload->RemoveField(TEXT("program"));
    TArray<TSharedPtr<FJsonValue>> Storeys, Openings = Program::Objects(Payload, TEXT("openings")), Stairs, Rooms, Doors;
    for (int32 S = 0; S < Ask.Heights.Num(); ++S)
    {
        TSharedPtr<FJsonObject> Storey = MakeShared<FJsonObject>();
        Storey->SetNumberField(TEXT("heightCm"), Ask.Heights[S]);
        TArray<TSharedPtr<FJsonValue>> Of;
        for (int32 I = 0; I < Ask.Rooms.Num(); ++I)
        {
            if (Ask.Rooms[I].Storey != S) continue;
            const FIntRect& R = Laid.Rects[I];
            TSharedPtr<FJsonObject> Room = MakeShared<FJsonObject>();
            Room->SetStringField(TEXT("name"), Name(I));
            Room->SetObjectField(TEXT("min"), PlanPoint(R.Min.X * Ask.Grid, R.Min.Y * Ask.Grid));
            Room->SetObjectField(TEXT("max"), PlanPoint(R.Max.X * Ask.Grid, R.Max.Y * Ask.Grid));
            Of.Add(MakeShared<FJsonValueObject>(Room));
        }
        Storey->SetArrayField(TEXT("rooms"), Of);
        Storeys.Add(MakeShared<FJsonValueObject>(Storey));
    }
    // The doors joining the rooms, the entrance, and a window in each room that asked for an outer wall.
    for (const FIntPoint& D : Laid.Doors)
    {
        TSharedPtr<FJsonObject> O = MakeShared<FJsonObject>();
        O->SetArrayField(TEXT("between"), PlanPair(Name(D.X), Name(D.Y))->AsArray());
        Openings.Add(MakeShared<FJsonValueObject>(O));
        Doors.Add(PlanPair(Name(D.X), Name(D.Y)));
    }
    const FIntRect& Front = Laid.Rects[Ask.Entrance];
    const bool bBeside = Laid.OuterSide[Ask.Entrance] == Laid.EntranceSide && Ask.Rooms[Ask.Entrance].bOutside;
    const double Wall = (Laid.EntranceSide < 2 ? Front.Height() : Front.Width()) * Ask.Grid;
    for (int32 I = 0; I < Ask.Rooms.Num(); ++I)
    {
        const bool bEntrance = I == Ask.Entrance, bWindow = Ask.Rooms[I].bOutside && Laid.OuterSide[I] != INDEX_NONE;
        for (int32 K = bEntrance ? 0 : 1; K < (bWindow ? 2 : 1); ++K)
        {
            TSharedPtr<FJsonObject> O = MakeShared<FJsonObject>();
            O->SetStringField(TEXT("room"), Name(I));
            O->SetStringField(TEXT("side"), Program::SideNames[K == 0 ? Laid.EntranceSide : Laid.OuterSide[I]]);
            O->SetStringField(TEXT("kind"), K == 0 ? TEXT("door") : TEXT("window"));
            // A door and a window in one wall: the door at its start, the window at its end.
            if (bEntrance && bBeside) O->SetNumberField(TEXT("alongCm"), K == 0 ? Ask.Thickness + 0.5 * Ask.Door : Wall - Ask.Thickness - 0.5 * Ask.Window);
            Openings.Add(MakeShared<FJsonValueObject>(O));
        }
    }
    for (const Program::FAskStair& S : Ask.Stairs)
    {
        TSharedPtr<FJsonObject> O = MakeShared<FJsonObject>();
        O->SetStringField(TEXT("from"), Name(S.From));
        O->SetStringField(TEXT("to"), Name(S.To));
        O->SetStringField(TEXT("kind"), S.bRamp ? TEXT("ramp") : TEXT("stairs"));
        if (S.Width > 0.0) O->SetNumberField(TEXT("widthCm"), S.Width);
        if (S.bRamp) O->SetNumberField(TEXT("slopeDeg"), S.SlopeDeg);
        Stairs.Add(MakeShared<FJsonValueObject>(O));
    }
    OutPayload->SetArrayField(TEXT("storeys"), Storeys);
    OutPayload->SetArrayField(TEXT("openings"), Openings);
    OutPayload->SetArrayField(TEXT("stairs"), Stairs);
    // What the solver did: each room's area against the one asked, the doors it added, how long and how many cuts.
    double Miss = 0.0;
    for (int32 I = 0; I < Ask.Rooms.Num(); ++I)
    {
        const FIntRect& R = Laid.Rects[I];
        const double Area = R.Area() * Ask.Grid * Ask.Grid / 10000.0;
        Miss += FMath::Abs(Area - Ask.Rooms[I].Target / 10000.0);
        TSharedPtr<FJsonObject> Room = MakeShared<FJsonObject>();
        Room->SetStringField(TEXT("name"), Name(I));
        Room->SetNumberField(TEXT("storey"), Ask.Rooms[I].Storey);
        Room->SetNumberField(TEXT("areaM2"), Area);
        Room->SetNumberField(TEXT("askedM2"), Ask.Rooms[I].Target / 10000.0);
        Room->SetObjectField(TEXT("sizeCm"), PlanPoint(R.Width() * Ask.Grid, R.Height() * Ask.Grid));
        if (Laid.OuterSide[I] != INDEX_NONE) Room->SetStringField(TEXT("outerSide"), Program::SideNames[Laid.OuterSide[I]]);
        Rooms.Add(MakeShared<FJsonValueObject>(Room));
    }
    OutLayout = MakeShared<FJsonObject>();
    OutLayout->SetStringField(TEXT("solver"), TEXT("cp-sat"));
    OutLayout->SetBoolField(TEXT("optimal"), Laid.bOptimal);
    OutLayout->SetNumberField(TEXT("seconds"), Laid.Seconds);
    OutLayout->SetNumberField(TEXT("cuts"), Laid.Cuts);
    OutLayout->SetNumberField(TEXT("missM2"), Miss);
    OutLayout->SetNumberField(TEXT("gridCm"), Ask.Grid);
    OutLayout->SetObjectField(TEXT("footprint"), PlanPoint(FMath::FloorToDouble(Ask.Footprint.X / Ask.Grid + 1e-6) * Ask.Grid, FMath::FloorToDouble(Ask.Footprint.Y / Ask.Grid + 1e-6) * Ask.Grid));
    TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
    Entry->SetStringField(TEXT("room"), Name(Ask.Entrance));
    Entry->SetStringField(TEXT("side"), Program::SideNames[Laid.EntranceSide]);
    OutLayout->SetObjectField(TEXT("entrance"), Entry);
    OutLayout->SetArrayField(TEXT("rooms"), Rooms);
    OutLayout->SetArrayField(TEXT("doors"), Doors);
}

// Whether the written plan reads and its doors and flights are placed, for the agent widths Ask was laid for.
bool Holds(const TSharedPtr<FJsonObject>& Stated, const Program::FAsk& Ask, FString& Why)
{
    FPlan Plan;
    FString Code;
    if (!ReadPlan(Stated, Plan, Why, Code)) return false;
    Plan.Passage = Ask.Door;
    for (FOpening& O : Plan.Openings)
    {
        if (O.bAgentWidth) O.Width = FMath::Max(O.Width, Ask.Door);
    }
    for (FStair& S : Plan.Stairs)
    {
        if (S.bAgentWidth) S.Width = FMath::Max(S.Width, Ask.Flight);
    }
    return PlaceOpenings(Plan, Why) && PlaceStairs(Plan, Why);
}
} // namespace

bool LayProgram(const TSharedPtr<FJsonObject>& Payload, double Door, double Flight, TSharedPtr<FJsonObject>& OutPayload, TSharedPtr<FJsonObject>& OutLayout, FString& Why, FString& Code)
{
    Code = TEXT("INVALID_ARGUMENT");
    const TSharedPtr<FJsonObject>* Asked = nullptr;
    if (!Payload->TryGetObjectField(TEXT("program"), Asked) || Payload->HasField(TEXT("storeys")))
    {
        Why = TEXT("A floor plan states either storeys (rooms laid by hand) or program (rooms to lay), not both.");
        return false;
    }
    Program::FAsk Ask;
    if (!Program::ReadAsk(*Asked, Program::Number(Payload, TEXT("thicknessCm"), 20.0), Ask, Why)) return false;
    Ask.StepRise = FMath::Max(5.0, Program::Number(Payload, TEXT("stepRiseCm"), 18.0));
    Ask.Tread = FMath::Max(15.0, Program::Number(Payload, TEXT("treadCm"), 30.0));
    Ask.Door = FMath::Max(100.0, Door);
    Ask.Flight = FMath::Max(120.0, Flight);
    // A flight longer than the footprint fits no plan (and is counted in whole grid cells below).
    for (const Program::FAskStair& Stair : Ask.Stairs)
    {
        if (Ask.Run(Stair) > Ask.Footprint.GetMax())
        {
            Code = TEXT("STAIRS_DO_NOT_FIT");
            Why = FString::Printf(TEXT("The flight from %s to %s runs %.0f cm (stepRiseCm, treadCm, slopeDeg and the storey's height), longer than the footprint's %.0f cm side."),
                                  *Ask.Rooms[Stair.From].Name, *Ask.Rooms[Stair.To].Name, Ask.Run(Stair), Ask.Footprint.GetMax());
            return false;
        }
    }
    // The plan's own rules are the check: its doors and flights placed as compile_floor_plan places them. A flight that
    // finds no place clear of the doors with each room joined round it asks its two rooms to overlap a cell more.
    for (int32 Round = 0;; ++Round)
    {
        const Program::FLaid Laid = Program::Lay(Ask);
        if (!Laid.bLaid)
        {
            Code = TEXT("NO_LAYOUT");
            Why = FString::Printf(TEXT("The room program could not be laid: %s."), *Laid.Why);
            return false;
        }
        WritePlan(Payload, Ask, Laid, OutPayload, OutLayout);
        FString Unfit;
        if (Holds(OutPayload, Ask, Unfit))
        {
            OutLayout->SetNumberField(TEXT("stairRounds"), Round);
            return true;
        }
        if (Round == 5 || Ask.Stairs.Num() == 0)
        {
            Code = TEXT("NO_LAYOUT");
            Why = FString::Printf(TEXT("The room program was laid, but its plan does not hold: %s"), *Unfit);
            return false;
        }
        for (Program::FAskStair& S : Ask.Stairs) ++S.Slack;
    }
}
} // namespace McpFloorPlan
