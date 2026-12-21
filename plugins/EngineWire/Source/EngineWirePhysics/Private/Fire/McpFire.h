// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Fire/McpFireModel.h"

class AActor;
class FJsonObject;
namespace McpPhysicsLatent
{
struct FDeadline;
}
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;
class UWorld;

// Fire spread over a level (animation_physics audit_fire_spread, compile_fire_spread). The ground under a region is
// cut into square cells by the level's own traces, each cell given a fuel model by the actor it lies on; the spread
// rate along each of 16 directions out of a cell comes from Rothermel's model (McpFireModel.h) on the cell's slope,
// and the fire's arrival time at every cell is the least travel time over the grid (Dijkstra over the 16-neighbour
// stencil, each step's time half the step over each end cell's rate, as minimum travel time models take it; Finney
// 2002). The weather is a box of ranges, not a point: the proof (McpFireBounds.cpp) evaluates the model in outward-
// rounded intervals over sub-boxes of it, and the least travel time with every rate at its proven upper bound is a lower
// bound on arrival (and the upper bounds' at their lower bounds an upper bound), since least travel time only grows
// as a step's time grows. Sub-boxes are cut where the enclosure is widest. The proof runs off the game thread under one
// deadline (budgetMs, McpPhysicsLatent.h), from what the call and the level gave as plain data. The compile writes a
// director Blueprint of plain engine nodes (McpFireRecipe.cpp) that draws a weather from the box when Play starts,
// computes the same rates, burns the grid as game time passes and shows it on instanced cells (McpFireLook.cpp); its
// kept Play test checks that every watched cell burns at a time inside the proven bounds.
namespace McpFire
{
inline const TCHAR* const Tag = TEXT("EngineWire fire spread");
inline constexpr int32 Dirs = 16;
inline constexpr double CmPerFt = 30.48;
inline constexpr double FtMinPerMs = 196.850393700787; // 1 m/s in ft/min
inline constexpr double NoRate = 1e-6;                  // ft/min: a step with a rate at or below this is not crossed
inline constexpr double Never = 1e9;                    // minutes: not reached
inline constexpr int32 MaxCells = 6400;                 // a grid's cells, each side at least 2
inline constexpr double MinCellCm = 25.0, MaxCellCm = 2000.0;
/** The stencil: the 8 neighbours and the 8 knight's moves, counterclockwise from +X. */
inline constexpr int32 StepX[Dirs] = {1, 2, 1, 1, 0, -1, -1, -2, -1, -2, -1, -1, 0, 1, 1, 2};
inline constexpr int32 StepY[Dirs] = {0, 1, 1, 2, 1, 2, 1, 1, 0, -1, -1, -2, -1, -2, -1, -1};

/** One of the 13 Anderson fuel models' beds; false for any other number. */
bool FuelBed(int32 Number, FFuelBed& Out);
FString FuelName(int32 Number);

/** The weather's axes: dead 1, 10 and 100 h and live herbaceous and woody moisture (fractions), the 20 ft wind (m/s)
 *  and the direction it blows toward (degrees, the level's yaw: 0 along +X, 90 along +Y). */
enum EAxis : int32
{
    AxisM1,
    AxisM10,
    AxisM100,
    AxisHerb,
    AxisWoody,
    AxisWind,
    AxisToward,
    AxisCount
};
struct FWeatherBox
{
    double Lo[AxisCount] = {0.06, 0.07, 0.08, 0.6, 0.9, 0.0, 0.0};
    double Hi[AxisCount] = {0.06, 0.07, 0.08, 0.6, 0.9, 0.0, 0.0};
};
const TCHAR* AxisName(int32 Axis);
// MSVC settles how a function returns a struct where the function is declared, and a template's struct that nothing
// has instantiated by then is C4686 at every call. Asking for the two sizes instantiates both first.
static_assert(sizeof(TWeather<double>) > 0 && sizeof(TWeather<FInterval>) > 0, "both weathers are complete types");
TWeather<double> PointWeather(const double V[AxisCount]);
TWeather<FInterval> BoxWeather(const FWeatherBox& Box);

/** The fuel grid: cell (ix, iy) is index iy * Nx + ix, its centre Origin + (ix, iy) * CellCm at the ground's height. */
struct FGrid
{
    FVector Origin = FVector::ZeroVector;
    double CellCm = 100.0;
    int32 Nx = 0, Ny = 0;
    double MaxSlope = 1.0;            // a step that climbs or drops more than this over its run is not crossed
    TArray<FFuelBed> Beds;            // the fuel models in use, by slot
    TArray<int32> Fuel;               // the cell's slot in Beds, or -1 (no ground, or not burnable)
    TArray<double> Z;                 // cm
    TArray<TGround<double>> Ground;   // per cell, its PhiS for its own fuel
    TArray<int32> Nb;                 // per cell and direction: the cell the step reaches, or -1
    TArray<double> HalfFt;            // half the step's length over the ground, ft
    TArray<double> Ex, Ey, Ez;        // the step's direction on the cell's slope plane
    TArray<int32> Ignitions;

    int32 Num() const { return Nx * Ny; } // at most MaxCells: SizeGrid sizes every grid a call makes
    FVector Centre(int32 Cell) const { return FVector(Origin.X + (Cell % Nx) * CellCm, Origin.Y + (Cell / Nx) * CellCm, Z.IsValidIndex(Cell) ? Z[Cell] : Origin.Z); }
    /** The cell under a point, or -1 outside the grid. */
    int32 CellAt(double X, double Y) const;
};

/** The cells of a region Size (cm, along X and Y) centred on Centre, CellCm a side: Nx, Ny and Origin set. Every size
 *  is checked as a double before it becomes a count, so no side or product can wrap: false with Why when CellCm is not
 *  in [MinCellCm, MaxCellCm], Centre or Size is not finite, Size is not above 0, or the cells would be more than
 *  MaxCells (McpFireSpec.cpp). */
bool SizeGrid(const FVector& Centre, const FVector& Size, double CellCm, FGrid& Grid, FString& Why);

/** Ground (slope and upslope direction) and steps from Z and Fuel (McpFireGrid.cpp). A cell's slope is taken from the
 *  neighbours of its own kind only: burnable ground no steeper than MaxSlope from it, so a wall, a roof or a prop beside
 *  it gives no slope (a cell with none on a side takes the other side's, with none on either a level ground). */
void Connect(FGrid& Grid);

/** Every cell's rate along each direction under one weather (ft/min, cell * Dirs + direction). */
void PointRates(const FGrid& Grid, const TWeather<double>& Weather, TArray<double>& Rate);
/** The same under a box of weather: proven lower and upper bounds. */
void BoxRates(const FGrid& Grid, const TWeather<FInterval>& Weather, TArray<double>& Lo, TArray<double>& Hi);

enum class ERound : uint8
{
    Nearest,
    Down,
    Up
};
/** Least travel time (minutes) from the ignitions to every cell (Never where unreached), each step's time half its
 *  length over each end's rate, summed with Round (Down for a proven lower bound, Up for an upper one). */
void Arrivals(const FGrid& Grid, const TArray<double>& Rate, ERound Round, TArray<double>& Out);

/** The proof over a box (McpFireBounds.cpp). */
struct FBounds
{
    TArray<double> Lo, Hi;              // proven arrival bounds, minutes
    TArray<double> SeenLo, SeenHi;      // the range the sampled weathers gave (inside the proven one)
    int32 Boxes = 0, Samples = 0, Outside = 0; // Outside: cells a sampled weather burns outside the proof (a fault if ever > 0)
    double WorstWidth = 0.0;            // the widest relative enclosure left over the focus cells
    const TCHAR* StoppedBy = TEXT("tolerance"); // what ended the cutting: tolerance, maxBoxes, budgetMs, or point (nothing to cut)
    double Seconds = 0.0;               // wall time from the call's start, its ground traces included, to the proof's end (set by the handler)
};
/** The box proven and sampled: the whole box's enclosure and its centre's sample always; then the other samples, then the
 *  cuts, each only while Deadline has not passed. A focus cell some weather of a sub-box truly leaves unreached (its
 *  wettest corner, McpFireBounds.cpp) is settled there: no cut can bound it. */
FBounds Prove(const FGrid& Grid, const FWeatherBox& Box, const TArray<int32>& Focus, int32 MaxBoxes, double Tolerance, int32 MaxSamples,
              const McpPhysicsLatent::FDeadline& Deadline);

/** What a call asks for, read and the grid built by the level's traces (McpFireSpec.cpp). */
struct FSpec
{
    FGrid Grid;
    FWeatherBox Box;
    TArray<int32> Watch;               // cells the report and Play test follow
    TArray<FString> Unmapped;          // actors whose fuel came from the default
    int32 Hidden = 0;                  // actors the ground traces passed through: outside the caller's paths, never named
    int32 MaxBoxes = 32, MaxSamples = 64;
    double Tolerance = 0.02;
    int32 BudgetMs = 30000;            // the proof's wall-clock budget
};
bool ReadSpec(UWorld& World, const TSharedPtr<FJsonObject>& Payload, const TArray<const AActor*>& Ignore, FSpec& Out, FString& Why, FString& Code);

/** The ground under every cell by the level's own visibility traces straight down, from TraceSpanCm above Grid.Origin.Z
 *  to as far below (McpFireGround.cpp): Grid.Z (NaN where nothing was met) and each cell's fuel model Number (the one
 *  ByActor gives the actor met, else Default); Unmapped the actors met that ByActor names not. An actor the caller may
 *  not see is passed through, as if absent, and counted in Hidden. */
inline constexpr double TraceSpanCm = 1e5;
void TraceGround(UWorld& World, const TArray<const AActor*>& Ignore, const TMap<const AActor*, int32>& ByActor, int32 Default, FGrid& Grid, TArray<int32>& Number,
                 TArray<FString>& Unmapped, int32& Hidden);

/** The report of a proof: per watched cell, totals, and the weather box. */
TSharedPtr<FJsonObject> Report(const FSpec& Spec, const FBounds& Bounds);

/** The handlers. */
bool HandleAuditFire(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleCompileFire(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpFire
