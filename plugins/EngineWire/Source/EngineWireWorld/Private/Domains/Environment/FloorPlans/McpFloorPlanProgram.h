// Copyright (c) 2025 EngineWire Contributors
// compile_floor_plan's room program (McpFloorPlanProgram.cpp reads it and writes the plan; McpFloorPlanProgramSolve.cpp
// lays it): the plan's E1 constraint layout for architecture. A footprint and the rooms each storey needs (an area
// with bounds, a shortest side, a longest-to-shortest ratio, whether it needs an outer wall for a window), the pairs
// that need a door between them, the entrance and the stairs. CP-SAT lays every storey as rectangles on a grid that
// tile the footprint exactly (no two overlap, every one inside, their areas summing to the footprint's), each pair
// asked to meet sharing a wall a door wide, each room asked for one on an outer wall a window wide, the entrance room
// on the outside, and the two rooms of a flight overlapping by the flight and its landings; the areas asked are met
// as closely as can be (the sum of their misses minimised). Every room must be reached from the entrance through
// doors: a logic-based Benders loop solves, finds the rooms no wall a door wide joins to the entrance's side, and adds
// the cut that some room of that set shares such a wall with a room outside it, until every room is joined.
#pragma once

#include "CoreMinimal.h"

class FJsonObject;
class FJsonValue;

namespace McpFloorPlan
{
namespace Program
{
struct FAskRoom
{
    FString Name;
    int32 Storey = 0;
    double Target = 0.0, MinArea = 0.0, MaxArea = 0.0; // cm2
    double MinSide = 200.0, MaxAspect = 3.0;
    bool bOutside = false;
};

// A flight or ramp from a room up to one on the storey above.
struct FAskStair
{
    int32 From = INDEX_NONE, To = INDEX_NONE;
    bool bRamp = false;
    double Width = -1.0, SlopeDeg = 30.0; // < 0: as wide as the level's agent walks an open flight
    int32 Slack = 0;                       // grid cells more its rooms overlap by across it (the plan check asks)
};

struct FAsk
{
    FVector2D Footprint = FVector2D::ZeroVector; // cm
    double Grid = 50.0, Budget = 10.0;
    int32 Seed = 1;
    TArray<double> Heights;                      // per storey
    TArray<FAskRoom> Rooms;
    TArray<FIntPoint> Adjacent;                  // room pairs that need a door between them
    TArray<FAskStair> Stairs;
    int32 Entrance = INDEX_NONE, EntranceSide = INDEX_NONE; // side 0 +X, 1 -X, 2 +Y, 3 -Y; none: any
    double Door = 120.0, Window = 120.0, Thickness = 20.0, Flight = 120.0, StepRise = 18.0, Tread = 30.0;
    int32 Cells(double Cm) const { return FMath::CeilToInt(Cm / Grid - 1e-6); }
    double StairWidth(const FAskStair& S) const { return S.Width > 0.0 ? S.Width : Flight; }
    /** The run a flight or ramp needs up its storey, with one step to spare for a lower riser, cm. */
    double Run(const FAskStair& S) const;
};

struct FLaid
{
    bool bLaid = false, bOptimal = false, bInfeasible = false;
    TArray<FIntRect> Rects;                      // per room, grid cells
    TArray<int32> OuterSide;                     // per room: an outer side it holds a window wide, or none
    int32 EntranceSide = INDEX_NONE;             // the outer side the entrance door is in
    TArray<FIntPoint> Doors;                     // the required pairs and a door per room joining the rest to the entrance
    double Seconds = 0.0, Objective = 0.0;
    int32 Cuts = 0;
    FString Why;
};

extern const TCHAR* const SideNames[4]; // +X, -X, +Y, -Y
double Number(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field, double Default);
int32 SideOf(const FString& Text);
TArray<TSharedPtr<FJsonValue>> Objects(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field);

/** The program a call states; false with why. */
bool ReadAsk(const TSharedPtr<FJsonObject>& Program, double Thickness, FAsk& Out, FString& OutWhy);
FLaid Lay(const FAsk& Ask);
} // namespace Program

/** Payload's program laid into the storeys, openings and stairs a plan states: OutPayload is Payload with them written
    in (openings it gives kept), OutLayout what the solver did. Door is the door width the level's agent passes.
    False with why and code (INVALID_ARGUMENT, NO_LAYOUT). */
bool LayProgram(const TSharedPtr<FJsonObject>& Payload, double Door, double Flight, TSharedPtr<FJsonObject>& OutPayload,
                TSharedPtr<FJsonObject>& OutLayout, FString& OutWhy, FString& OutCode);
} // namespace McpFloorPlan
