// Copyright (c) 2025 EngineWire Contributors
//
// compile_floor_plan's plan as the call states it (McpFloorPlan.h): storeys of named rooms, openings, stairs or ramps.

#include "Domains/Environment/FloorPlans/McpFloorPlan.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

namespace McpFloorPlan
{
double FPlan::Elevation(int32 Storey) const
{
    double Z = Origin.Z;
    for (int32 K = 0; K < Storey && K < Heights.Num(); ++K) Z += Heights[K];
    return Z;
}

namespace
{
const TCHAR* const Sides[] = {TEXT("+X"), TEXT("-X"), TEXT("+Y"), TEXT("-Y")};

bool Point2(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field, FVector2D& Out)
{
    const TSharedPtr<FJsonObject>* Point = nullptr;
    return Object->TryGetObjectField(Field, Point) && (*Point)->TryGetNumberField(TEXT("x"), Out.X) && (*Point)->TryGetNumberField(TEXT("y"), Out.Y);
}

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
        if (Text.Equals(Sides[Side], ESearchCase::IgnoreCase)) return Side;
    }
    return INDEX_NONE;
}
} // namespace

bool ReadPlan(const TSharedPtr<FJsonObject>& Payload, FPlan& Out, FString& Why, FString& Code)
{
    Code = TEXT("INVALID_ARGUMENT");
    const TSharedPtr<FJsonObject>* Location = nullptr;
    if (Payload->TryGetObjectField(TEXT("location"), Location))
    {
        Out.Origin = FVector(Number(*Location, TEXT("x"), 0.0), Number(*Location, TEXT("y"), 0.0), Number(*Location, TEXT("z"), 0.0));
    }
    Out.Thickness = Number(Payload, TEXT("thicknessCm"), 20.0);
    Out.StepRise = Number(Payload, TEXT("stepRiseCm"), 18.0);
    Out.Tread = Number(Payload, TEXT("treadCm"), 30.0);
    const TSharedPtr<FJsonObject>* Roof = nullptr;
    bool bRoof = true;
    if (Payload->TryGetBoolField(TEXT("roof"), bRoof)) Out.bRoof = bRoof;
    else if (Payload->TryGetObjectField(TEXT("roof"), Roof))
    {
        Out.Eaves = Number(*Roof, TEXT("eavesCm"), Out.Eaves);
        Out.RoofThickness = Number(*Roof, TEXT("thicknessCm"), Out.Thickness);
    }
    if (Out.Thickness < 1.0 || Out.Thickness > 200.0 || Out.Eaves < 0.0 || Out.RoofThickness < 1.0 || Out.StepRise < 5.0 || Out.Tread < 15.0)
    {
        Why = TEXT("thicknessCm is 1-200, roof.eavesCm at least 0, roof.thicknessCm at least 1, stepRiseCm at least 5, treadCm at least 15.");
        return false;
    }
    const TArray<TSharedPtr<FJsonValue>>* Storeys = nullptr;
    if (!Payload->TryGetArrayField(TEXT("storeys"), Storeys) || Storeys->Num() < 1 || Storeys->Num() > 8)
    {
        Why = TEXT("storeys lists 1-8 storeys, each {heightCm, rooms: [{name, min: {x, y}, max: {x, y}}]}.");
        return false;
    }
    for (int32 Storey = 0; Storey < Storeys->Num(); ++Storey)
    {
        const TSharedPtr<FJsonObject> Entry = (*Storeys)[Storey]->AsObject();
        const TArray<TSharedPtr<FJsonValue>>* Rooms = nullptr;
        if (!Entry.IsValid() || !Entry->TryGetArrayField(TEXT("rooms"), Rooms) || Rooms->Num() < 1 || Rooms->Num() > 32)
        {
            Why = FString::Printf(TEXT("storeys[%d] lists 1-32 rooms."), Storey);
            return false;
        }
        Out.Heights.Add(Number(Entry, TEXT("heightCm"), 300.0));
        if (Out.Heights.Last() < Out.Thickness + 150.0)
        {
            Why = FString::Printf(TEXT("storeys[%d].heightCm is at least thicknessCm + 150."), Storey);
            return false;
        }
        for (const TSharedPtr<FJsonValue>& Value : *Rooms)
        {
            const TSharedPtr<FJsonObject> Room = Value->AsObject();
            FRoom& R = Out.Rooms.AddDefaulted_GetRef();
            R.Storey = Storey;
            if (!Room.IsValid() || !Room->TryGetStringField(TEXT("name"), R.Name) || R.Name.IsEmpty() || !Point2(Room, TEXT("min"), R.Rect.Min) || !Point2(Room, TEXT("max"), R.Rect.Max)
                || R.Rect.Size().GetMin() < 2.0 * Out.Thickness + 50.0 || R.Rect.Size().GetMax() > 10000.0)
            {
                Why = FString::Printf(TEXT("storeys[%d]: each room is {name, min: {x, y}, max: {x, y}}, at least 2 x thicknessCm + 50 cm and at most 100 m a side."), Storey);
                return false;
            }
            for (int32 Other = 0; Other + 1 < Out.Rooms.Num(); ++Other)
            {
                const FRoom& O = Out.Rooms[Other];
                if (O.Name == R.Name)
                {
                    Why = FString::Printf(TEXT("two rooms are named '%s': each needs its own name."), *R.Name);
                    return false;
                }
                if (O.Storey == Storey && O.Rect.Overlaps(R.Rect))
                {
                    Why = FString::Printf(TEXT("rooms '%s' and '%s' overlap on storey %d: rooms of a storey may share an edge, not floor."), *O.Name, *R.Name, Storey);
                    return false;
                }
            }
        }
    }
    const auto RoomOf = [&](const FString& Name) { return Out.Rooms.IndexOfByPredicate([&](const FRoom& R) { return R.Name == Name; }); };
    const TArray<TSharedPtr<FJsonValue>>* Openings = nullptr;
    for (const TSharedPtr<FJsonValue>& Value : Payload->TryGetArrayField(TEXT("openings"), Openings) ? *Openings : TArray<TSharedPtr<FJsonValue>>())
    {
        const TSharedPtr<FJsonObject> Entry = Value->AsObject();
        FOpening& O = Out.Openings.AddDefaulted_GetRef();
        const TArray<TSharedPtr<FJsonValue>>* Between = nullptr;
        FString Room, Side, Kind = TEXT("door");
        if (Entry.IsValid()) Entry->TryGetStringField(TEXT("kind"), Kind);
        O.bWindow = Kind.Equals(TEXT("window"), ESearchCase::IgnoreCase);
        if (Entry.IsValid() && Entry->TryGetArrayField(TEXT("between"), Between) && Between->Num() == 2)
        {
            O.A = RoomOf((*Between)[0]->AsString());
            O.B = RoomOf((*Between)[1]->AsString());
        }
        else if (Entry.IsValid() && Entry->TryGetStringField(TEXT("room"), Room) && Entry->TryGetStringField(TEXT("side"), Side))
        {
            O.A = RoomOf(Room);
            O.Side = SideOf(Side);
        }
        const bool bShape = Entry.IsValid() && O.A != INDEX_NONE && (O.Side != INDEX_NONE || (O.B != INDEX_NONE && O.B != O.A && Out.Rooms[O.B].Storey == Out.Rooms[O.A].Storey));
        if (!bShape || (!O.bWindow && !Kind.Equals(TEXT("door"), ESearchCase::IgnoreCase)))
        {
            Why = TEXT("openings entries are {between: [room, room]} (two rooms of one storey) or {room, side: +X, -X, +Y or -Y}, kind door or window.");
            return false;
        }
        O.Width = Number(Entry, TEXT("widthCm"), O.bWindow ? 120.0 : 100.0);
        O.bAgentWidth = !O.bWindow && !Entry->HasField(TEXT("widthCm"));
        O.Height = Number(Entry, TEXT("heightCm"), O.bWindow ? 120.0 : 210.0);
        O.Sill = O.bWindow ? Number(Entry, TEXT("sillCm"), 90.0) : 0.0;
        O.Along = Number(Entry, TEXT("alongCm"), -1.0);
        const double Clear = Out.Heights[Out.Rooms[O.A].Storey] - Out.Thickness;
        if (O.Width < 10.0 || O.Height < 10.0 || O.Sill < 0.0 || O.Sill + O.Height > Clear)
        {
            Why = FString::Printf(TEXT("an opening of room '%s': widthCm and heightCm at least 10, and sillCm + heightCm within the storey's %.0f cm under the slab above."), *Out.Rooms[O.A].Name, Clear);
            return false;
        }
    }
    const TArray<TSharedPtr<FJsonValue>>* Stairs = nullptr;
    for (const TSharedPtr<FJsonValue>& Value : Payload->TryGetArrayField(TEXT("stairs"), Stairs) ? *Stairs : TArray<TSharedPtr<FJsonValue>>())
    {
        const TSharedPtr<FJsonObject> Entry = Value->AsObject();
        FStair& S = Out.Stairs.AddDefaulted_GetRef();
        FString From, To, Kind = TEXT("stairs"), Direction;
        if (Entry.IsValid())
        {
            Entry->TryGetStringField(TEXT("from"), From);
            Entry->TryGetStringField(TEXT("to"), To);
            Entry->TryGetStringField(TEXT("kind"), Kind);
        }
        S.From = RoomOf(From);
        S.To = RoomOf(To);
        S.bRamp = Kind.Equals(TEXT("ramp"), ESearchCase::IgnoreCase);
        if (!Entry.IsValid() || S.From == INDEX_NONE || S.To == INDEX_NONE || Out.Rooms[S.To].Storey != Out.Rooms[S.From].Storey + 1
            || (!S.bRamp && !Kind.Equals(TEXT("stairs"), ESearchCase::IgnoreCase)))
        {
            Why = TEXT("stairs entries are {from: a room, to: a room on the storey above it, kind: stairs or ramp}.");
            return false;
        }
        S.Width = Number(Entry, TEXT("widthCm"), 120.0);
        S.bAgentWidth = !Entry->HasField(TEXT("widthCm"));
        S.SlopeDeg = Number(Entry, TEXT("slopeDeg"), 30.0);
        S.bPlaced = Point2(Entry, TEXT("at"), S.At) && Entry->TryGetStringField(TEXT("direction"), Direction);
        S.Dir = S.bPlaced ? SideOf(Direction) : 0;
        if (S.Width < 50.0 || S.SlopeDeg < 5.0 || S.SlopeDeg > 45.0 || S.Dir == INDEX_NONE)
        {
            Why = TEXT("a stair's widthCm is at least 50, a ramp's slopeDeg 5-45, and at goes with direction +X, -X, +Y or -Y.");
            return false;
        }
    }
    return true;
}
} // namespace McpFloorPlan
