// Copyright (c) 2025 EngineWire Contributors
// compile_floor_plan's room program as the call states it (McpFloorPlanProgram.h): the footprint, the rooms each storey
// needs, the doors asked between them, the entrance and the stairs, each checked before it is laid.
#include "Domains/Environment/FloorPlans/McpFloorPlanProgram.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

namespace McpFloorPlan
{
namespace Program
{
const TCHAR* const SideNames[4] = {TEXT("+X"), TEXT("-X"), TEXT("+Y"), TEXT("-Y")};
// The tallest storey, cm: its flights are counted in whole grid cells.
constexpr double MaxStoreyCm = 10000.0;

double Number(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field, double Default)
{
    double Value = Default;
    Object->TryGetNumberField(Field, Value);
    return Value;
}

int32 SideOf(const FString& Text)
{
    for (int32 Side = 0; Side < 4; ++Side)
    {
        if (Text.Equals(SideNames[Side], ESearchCase::IgnoreCase)) return Side;
    }
    return INDEX_NONE;
}

// Whether Value is a whole number from Low to High.
bool Whole(double Value, double Low, double High) { return FMath::IsFinite(Value) && Value == FMath::RoundToDouble(Value) && Value >= Low && Value <= High; }

TArray<TSharedPtr<FJsonValue>> Objects(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field)
{
    const TArray<TSharedPtr<FJsonValue>>* Array = nullptr;
    return Object->TryGetArrayField(Field, Array) ? *Array : TArray<TSharedPtr<FJsonValue>>();
}

bool ReadAsk(const TSharedPtr<FJsonObject>& Program, double Thickness, FAsk& Out, FString& Why)
{
    Out.Thickness = Thickness;
    const TSharedPtr<FJsonObject>* Footprint = nullptr;
    if (!Program->TryGetObjectField(TEXT("footprint"), Footprint) || !(*Footprint)->TryGetNumberField(TEXT("x"), Out.Footprint.X) || !(*Footprint)->TryGetNumberField(TEXT("y"), Out.Footprint.Y))
    {
        Why = TEXT("program.footprint is {x, y}: the building's outer size in cm.");
        return false;
    }
    Out.Grid = Number(Program, TEXT("gridCm"), 50.0);
    Out.Budget = Number(Program, TEXT("budgetSeconds"), 10.0);
    const double Seed = Number(Program, TEXT("seed"), 1.0);
    if (Out.Grid < 10.0 || Out.Grid > 100.0 || Out.Budget < 0.5 || Out.Budget > 120.0 || Out.Footprint.GetMin() < 3.0 * Out.Grid || Out.Footprint.GetMax() > 20000.0 ||
        !Whole(Seed, MIN_int32, MAX_int32))
    {
        Why = TEXT("program.gridCm is 10-100, budgetSeconds 0.5-120, footprint 3 grid cells to 200 m a side, and seed a 32-bit whole number.");
        return false;
    }
    Out.Seed = static_cast<int32>(Seed);
    const TArray<TSharedPtr<FJsonValue>> Rooms = Objects(Program, TEXT("rooms")), Storeys = Objects(Program, TEXT("storeys"));
    if (Rooms.Num() < 1 || Rooms.Num() > 64 || Storeys.Num() > 8)
    {
        Why = TEXT("program.rooms lists 1-64 rooms, and program.storeys at most 8 storeys.");
        return false;
    }
    for (const TSharedPtr<FJsonValue>& Value : Storeys)
    {
        const TSharedPtr<FJsonObject> Storey = Value->AsObject();
        Out.Heights.Add(Storey.IsValid() ? Number(Storey, TEXT("heightCm"), 300.0) : 0.0);
    }
    // The footprint's floor on the grid: each storey's rooms must be able to fill it, and no room is larger.
    const double Floor = FMath::FloorToDouble(Out.Footprint.X / Out.Grid + 1e-6) * FMath::FloorToDouble(Out.Footprint.Y / Out.Grid + 1e-6) * Out.Grid * Out.Grid;
    for (const TSharedPtr<FJsonValue>& Value : Rooms)
    {
        const TSharedPtr<FJsonObject> Room = Value->AsObject();
        FAskRoom& R = Out.Rooms.AddDefaulted_GetRef();
        double Area = 0.0;
        if (!Room.IsValid() || !Room->TryGetStringField(TEXT("name"), R.Name) || R.Name.IsEmpty() || !Room->TryGetNumberField(TEXT("areaM2"), Area) || Area <= 0.0)
        {
            Why = TEXT("program.rooms entries are {name, areaM2, storey?, minAreaM2?, maxAreaM2?, minSideCm?, maxAspect?, outside?}.");
            return false;
        }
        const double Storey = Number(Room, TEXT("storey"), 0.0);
        R.Target = Area * 10000.0;
        R.MinArea = Number(Room, TEXT("minAreaM2"), 0.8 * Area) * 10000.0;
        R.MaxArea = Number(Room, TEXT("maxAreaM2"), 1.25 * Area) * 10000.0;
        R.MinSide = Number(Room, TEXT("minSideCm"), 200.0);
        R.MaxAspect = Number(Room, TEXT("maxAspect"), 3.0);
        Room->TryGetBoolField(TEXT("outside"), R.bOutside);
        if (!Whole(Storey, 0.0, 7.0) || R.Target > Floor + 1.0 || R.MinArea < 0.0 || R.MinArea > R.Target + 1.0 || R.MaxArea < R.Target - 1.0 || R.MinSide < 2.0 * Thickness + 50.0 ||
            R.MinSide > Out.Footprint.GetMax() || R.MaxAspect < 1.0 || R.MaxAspect > 10.0)
        {
            Why = FString::Printf(TEXT("program room '%s': storey 0-7, 0 <= minAreaM2 <= areaM2 <= maxAreaM2, areaM2 at most the %.1f m2 footprint, minSideCm at least 2 x thicknessCm + 50 and at most the footprint's longer side, maxAspect 1-10."),
                                  *R.Name, Floor / 10000.0);
            return false;
        }
        R.Storey = static_cast<int32>(Storey);
        // No room is larger than its storey's floor, so a larger most is the floor: the model counts it in grid cells.
        R.MaxArea = FMath::Min(R.MaxArea, Floor);
        if (Out.Rooms.FilterByPredicate([&](const FAskRoom& O) { return O.Name == R.Name; }).Num() > 1)
        {
            Why = FString::Printf(TEXT("two program rooms are named '%s': each needs its own name."), *R.Name);
            return false;
        }
        while (Out.Heights.Num() <= R.Storey) Out.Heights.Add(300.0);
    }
    const auto RoomOf = [&](const FString& Name) { return Out.Rooms.IndexOfByPredicate([&](const FAskRoom& R) { return R.Name == Name; }); };
    // Each storey's rooms must be able to fill the footprint: their least areas fit it and their most cover it.
    for (int32 S = 0; S < Out.Heights.Num(); ++S)
    {
        double Least = 0.0, Most = 0.0;
        int32 Count = 0;
        for (const FAskRoom& R : Out.Rooms)
        {
            if (R.Storey != S) continue;
            Least += R.MinArea;
            Most += R.MaxArea;
            ++Count;
        }
        if (Out.Heights[S] < Thickness + 150.0 || Out.Heights[S] > MaxStoreyCm || Count < 1 || Count > 32 || Least > Floor + 1.0 || Most < Floor - 1.0)
        {
            Why = FString::Printf(TEXT("program storey %d: heightCm from thicknessCm + 150 to %.0f, and 1-32 rooms whose areas can fill the %.1f m2 footprint (they range %.1f-%.1f m2)."), S, MaxStoreyCm, Floor / 10000.0, Least / 10000.0, Most / 10000.0);
            return false;
        }
    }
    for (const TSharedPtr<FJsonValue>& Value : Objects(Program, TEXT("adjacent")))
    {
        const TArray<TSharedPtr<FJsonValue>>* Names = nullptr;
        const int32 A = Value->TryGetArray(Names) && Names->Num() == 2 ? RoomOf((*Names)[0]->AsString()) : INDEX_NONE;
        const int32 B = A != INDEX_NONE ? RoomOf((*Names)[1]->AsString()) : INDEX_NONE;
        if (B == INDEX_NONE || A == B || Out.Rooms[A].Storey != Out.Rooms[B].Storey)
        {
            Why = TEXT("program.adjacent entries are [room, room]: two rooms of one storey that need a door between them.");
            return false;
        }
        Out.Adjacent.AddUnique(FIntPoint(A, B));
    }
    TArray<bool> Reached;
    Reached.Init(false, Out.Heights.Num());
    Reached[0] = true;
    for (const TSharedPtr<FJsonValue>& Value : Objects(Program, TEXT("stairs")))
    {
        const TSharedPtr<FJsonObject> Entry = Value->AsObject();
        FAskStair& S = Out.Stairs.AddDefaulted_GetRef();
        FString From, To, Kind = TEXT("stairs");
        if (Entry.IsValid())
        {
            Entry->TryGetStringField(TEXT("from"), From);
            Entry->TryGetStringField(TEXT("to"), To);
            Entry->TryGetStringField(TEXT("kind"), Kind);
            S.Width = Number(Entry, TEXT("widthCm"), -1.0);
            S.SlopeDeg = Number(Entry, TEXT("slopeDeg"), 30.0);
        }
        S.From = RoomOf(From);
        S.To = RoomOf(To);
        S.bRamp = Kind.Equals(TEXT("ramp"), ESearchCase::IgnoreCase);
        if (S.From == INDEX_NONE || S.To == INDEX_NONE || Out.Rooms[S.To].Storey != Out.Rooms[S.From].Storey + 1 || (!S.bRamp && !Kind.Equals(TEXT("stairs"), ESearchCase::IgnoreCase))
            || (S.Width >= 0.0 && (S.Width < 50.0 || S.Width > Out.Footprint.GetMax())) || S.SlopeDeg < 5.0 || S.SlopeDeg > 45.0)
        {
            Why = TEXT("program.stairs entries are {from: a room, to: a room on the storey above it, kind: stairs or ramp, widthCm? at least 50 and at most the footprint's longer side, slopeDeg? 5-45}.");
            return false;
        }
        Reached[Out.Rooms[S.To].Storey] = true;
    }
    const int32 Unreached = Reached.Find(false);
    if (Unreached != INDEX_NONE)
    {
        Why = FString::Printf(TEXT("program storey %d has no stairs up to it: program.stairs needs a flight from a room below into one of its rooms."), Unreached);
        return false;
    }
    const TSharedPtr<FJsonObject>* Entrance = nullptr;
    FString Room, Side;
    Out.Entrance = Out.Rooms.IndexOfByPredicate([](const FAskRoom& R) { return R.Storey == 0; });
    if (Program->TryGetObjectField(TEXT("entrance"), Entrance))
    {
        Out.Entrance = (*Entrance)->TryGetStringField(TEXT("room"), Room) ? RoomOf(Room) : INDEX_NONE;
        Out.EntranceSide = (*Entrance)->TryGetStringField(TEXT("side"), Side) ? SideOf(Side) : INDEX_NONE;
        if (Out.Entrance == INDEX_NONE || Out.Rooms[Out.Entrance].Storey != 0 || (!Side.IsEmpty() && Out.EntranceSide == INDEX_NONE))
        {
            Why = TEXT("program.entrance is {room: a room on storey 0, side?: +X, -X, +Y or -Y}.");
            return false;
        }
    }
    return true;
}
} // namespace Program
} // namespace McpFloorPlan
