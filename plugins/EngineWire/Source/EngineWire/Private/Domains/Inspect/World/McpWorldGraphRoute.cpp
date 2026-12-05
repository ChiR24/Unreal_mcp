// Copyright (c) 2025 EngineWire Contributors
//
// The world graph's route between two spaces (McpWorldGraph.h): the shortest walk through the doors that join them,
// measured from the first space's middle through each door to the last space's middle.

#include "Domains/Inspect/World/McpWorldGraph.h"

namespace McpWorldGraph
{
bool FGraph::Route(int32 From, int32 To, TArray<int32>& OutSpaces, TArray<int32>& OutDoors, double& OutCm) const
{
    if (!Layout.Spaces.IsValidIndex(From) || !Layout.Spaces.IsValidIndex(To))
    {
        return false;
    }
    if (From == To)
    {
        OutSpaces.Add(From);
        OutCm = 0.0;
        return true;
    }
    // The metres through a space depend on the door it was entered by, so the search runs over doors crossed (a state
    // is a door and the side walked into: 2 * door + 0 into B, + 1 into A), not over spaces, whose single distance
    // missed shorter walks entering by another door.
    const TArray<McpLevelLayout::FDoor>& Doors = Layout.Doors;
    const int32 States = Doors.Num() * 2;
    const auto Into = [&Doors](int32 State) { return State % 2 == 0 ? Doors[State / 2].B : Doors[State / 2].A; };
    TArray<double> Dist;
    Dist.Init(TNumericLimits<double>::Max(), States);
    TArray<int32> Prev;
    Prev.Init(INDEX_NONE, States);
    TArray<bool> Done;
    Done.Init(false, States);
    for (int32 D = 0; D < Doors.Num(); ++D)
    {
        const double Out = FVector::Dist(Layout.Spaces[From].Center, Doors[D].Location);
        if (Doors[D].A == From) { Dist[2 * D] = Out; }
        if (Doors[D].B == From) { Dist[2 * D + 1] = Out; }
    }
    for (;;)
    {
        int32 U = INDEX_NONE;
        for (int32 I = 0; I < States; ++I)
        {
            if (!Done[I] && Dist[I] < TNumericLimits<double>::Max() && (U == INDEX_NONE || Dist[I] < Dist[U]))
            {
                U = I;
            }
        }
        if (U == INDEX_NONE)
        {
            break;
        }
        Done[U] = true;
        const int32 Space = Into(U);
        const FVector& Here = Doors[U / 2].Location;
        for (int32 E = 0; E < Doors.Num(); ++E)
        {
            const int32 Next = Doors[E].A == Space ? 2 * E : Doors[E].B == Space ? 2 * E + 1 : INDEX_NONE;
            const double Cost = Next == INDEX_NONE ? 0.0 : Dist[U] + FVector::Dist(Here, Doors[E].Location);
            if (Next != INDEX_NONE && E != U / 2 && !Done[Next] && Cost < Dist[Next])
            {
                Dist[Next] = Cost;
                Prev[Next] = U;
            }
        }
    }
    int32 Best = INDEX_NONE;
    OutCm = TNumericLimits<double>::Max();
    for (int32 State = 0; State < States; ++State)
    {
        const double Total = Dist[State] < TNumericLimits<double>::Max() && Into(State) == To
            ? Dist[State] + FVector::Dist(Doors[State / 2].Location, Layout.Spaces[To].Center) : TNumericLimits<double>::Max();
        if (Total < OutCm)
        {
            OutCm = Total;
            Best = State;
        }
    }
    if (Best == INDEX_NONE)
    {
        return false;
    }
    for (int32 State = Best; State != INDEX_NONE; State = Prev[State])
    {
        OutSpaces.Insert(Into(State), 0);
        OutDoors.Insert(State / 2, 0);
    }
    OutSpaces.Insert(From, 0);
    return true;
}
} // namespace McpWorldGraph
