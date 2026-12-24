// Copyright (c) 2025 EngineWire Contributors
//
// The streaming arithmetic of audit_world_partition (McpWorldPartitionAudit.h): where the spatial hash places each
// actor and what a loading range touches, measured; the rule set judges them (McpWorldPartitionAuditRules.cpp).

#include "Domains/LevelStructure/Audit/McpWorldPartitionAudit.h"

#include "Algo/BinarySearch.h"
#include "Foundation/Datalog/McpDatalog.h"

namespace McpWorldPartitionAudit
{
namespace
{
constexpr int32 MaxLevels = 16;
constexpr int32 Samples = 9;

int64 CellOf(double V, double Size)
{
    return int64(FMath::FloorToDouble(V / Size));
}

int64 Key(int64 X, int64 Y)
{
    return int64((uint64(X) << 32) | (uint64(Y) & 0xffffffffull));
}

// The cells of row Y (of size Size) that a disk of radius R about P touches, Lo to Hi: of the cells from the one holding
// P.X - R to the one holding P.X + R, those whose nearest point is within R. Each row is one run, so a range is counted
// row by row instead of cell by cell. False when the row is out of reach.
bool RowSpan(const FVector2D& P, int64 Y, double Size, double R, int64& Lo, int64& Hi)
{
    const double Dy = FMath::Max3(Y * Size - P.Y, 0.0, P.Y - (Y + 1) * Size);
    if (Dy > R)
    {
        return false;
    }
    const double Half = FMath::Sqrt(R * R - Dy * Dy);
    Lo = FMath::Max(CellOf(P.X - R, Size), int64(FMath::CeilToDouble((P.X - Half) / Size)) - 1);
    Hi = CellOf(P.X + Half, Size);
    return Lo <= Hi;
}

struct FCell
{
    int64 Y = 0;
    int64 X = 0;
    int32 Actors = 0;
    bool operator<(const FCell& Other) const { return Y != Other.Y ? Y < Other.Y : X < Other.X; }
};

// One grid level's occupied cells: by key as they fill, then sorted by row and column with the actors of every cell
// before each, so the actors a range loads are summed over the occupied rows it reaches.
struct FLevelCells
{
    TMap<int64, int32> Count;
    TArray<FCell> Sorted;
    TArray<int64> Before;

    void Order()
    {
        for (const TPair<int64, int32>& Cell : Count)
        {
            Sorted.Add({int64(int32(Cell.Key & 0xffffffff)), int64(int32(Cell.Key >> 32)), Cell.Value});
        }
        Sorted.Sort();
        Before.Add(0);
        for (const FCell& Cell : Sorted)
        {
            Before.Add(Before.Last() + Cell.Actors);
        }
    }

    // The actors in the cells a disk of radius R about P touches.
    int64 InRange(const FVector2D& P, double Size, double R) const
    {
        int64 Loaded = 0;
        const int64 Top = CellOf(P.Y + R, Size);
        for (int32 At = Algo::LowerBound(Sorted, FCell{CellOf(P.Y - R, Size), MIN_int64, 0}); At < Sorted.Num() && Sorted[At].Y <= Top;)
        {
            const int64 Y = Sorted[At].Y;
            int64 Lo = 0, Hi = 0;
            if (RowSpan(P, Y, Size, R, Lo, Hi))
            {
                Loaded += Before[Algo::UpperBound(Sorted, FCell{Y, Hi, 0})] - Before[Algo::LowerBound(Sorted, FCell{Y, Lo, 0})];
            }
            At = Algo::UpperBound(Sorted, FCell{Y, MAX_int64, 0});
        }
        return Loaded;
    }
};
} // namespace

int32 LevelFor(double CellSize, double Width)
{
    int32 Level = 0;
    while (Level < MaxLevels - 1 && Width > CellSize * double(1 << Level))
    {
        ++Level;
    }
    return Level;
}

int64 CellsInRange(double CellSize, double Range)
{
    int64 Worst = 0;
    for (int32 Sx = 0; Sx < Samples; ++Sx)
    {
        for (int32 Sy = 0; Sy < Samples; ++Sy)
        {
            const FVector2D P(CellSize * Sx / Samples, CellSize * Sy / Samples);
            int64 Count = 0;
            for (int64 Y = CellOf(P.Y - Range, CellSize); Y <= CellOf(P.Y + Range, CellSize); ++Y)
            {
                int64 Lo = 0, Hi = 0;
                Count += RowSpan(P, Y, CellSize, Range, Lo, Hi) ? Hi - Lo + 1 : 0;
            }
            Worst = FMath::Max(Worst, Count);
        }
    }
    return Worst;
}

void Measure(const FProblem& Problem, FResult& Result, McpDatalog::FFactSet& Facts)
{
    using McpDatalog::FValue;
    const auto N = [](int64 V) { return FValue::Number(V); };
    Result.Grids.SetNum(Problem.Grids.Num());
    TArray<TArray<FLevelCells>> Cells;
    Cells.SetNum(Problem.Grids.Num());
    for (int32 Index = 0; Index < Problem.Grids.Num(); ++Index)
    {
        Facts.Add(TEXT("grid"), {N(Index)});
    }
    for (int32 A = 0; A < Problem.Actors.Num(); ++A)
    {
        const FActor& Actor = Problem.Actors[A];
        if (!Actor.bSpatial)
        {
            Facts.Add(TEXT("not_spatial"), {N(A)});
            continue;
        }
        if (!Problem.Grids.IsValidIndex(Actor.Grid))
        {
            Facts.Add(TEXT("stray"), {N(A), FValue::Symbol(Actor.GridName)});
            continue;
        }
        // The cell size as the stats below take it: a size under 1 cm is measured as 1 cm.
        const double CellSize = FMath::Max(Problem.Grids[Actor.Grid].CellSize, 1.0);
        const FVector2D Size = Actor.Bounds.bIsValid ? Actor.Bounds.GetSize() : FVector2D::ZeroVector;
        const FVector2D Centre = Actor.Bounds.bIsValid ? Actor.Bounds.GetCenter() : FVector2D::ZeroVector;
        const int32 Level = LevelFor(CellSize, FMath::Max(Size.X, Size.Y));
        const double LevelSize = CellSize * double(1 << Level);
        const int64 X = CellOf(Centre.X, LevelSize), Y = CellOf(Centre.Y, LevelSize);
        Cells[Actor.Grid].SetNum(FMath::Max(Cells[Actor.Grid].Num(), Level + 1));
        ++Cells[Actor.Grid][Level].Count.FindOrAdd(Key(X, Y));
        // The cell as its key holds it: the low 32 bits of each coordinate.
        Facts.Add(TEXT("placed"), {N(A), N(Actor.Grid), N(Level), N(int32(X)), N(int32(Y))});
        Facts.Add(TEXT("hlod"), {N(A), N(Actor.bHlodRelevant), N(Actor.bHlodLayer)});
    }
    for (int32 Index = 0; Index < Problem.Grids.Num(); ++Index)
    {
        const FGrid& Grid = Problem.Grids[Index];
        FGridStats& Stats = Result.Grids[Index];
        const double C = FMath::Max(Grid.CellSize, 1.0);
        const double R = FMath::Max(Grid.LoadingRange, 0.0);
        Stats.LoadedCells = CellsInRange(C, R);
        Stats.LoadedAreaRatio = R > 0.0 ? Stats.LoadedCells * C * C / (PI * R * R) : 0.0;
        // The viewer at each occupied cell's centre, of whatever level (a level of big actors has none in the first): every
        // level's occupied cells within the range, their actors summed.
        for (FLevelCells& Level : Cells[Index])
        {
            Level.Order();
        }
        double Density = 0.0; // actors a square centimetre of the ground they stand on, every level's added up
        for (int32 Stand = 0; Stand < Cells[Index].Num(); ++Stand)
        {
            const double Side = C * double(1 << Stand);
            int32 Held = 0;
            for (const TPair<int64, int32>& Viewer : Cells[Index][Stand].Count)
            {
                Held += Viewer.Value;
                const FVector2D P((int32(Viewer.Key >> 32) + 0.5) * Side, (int32(Viewer.Key & 0xffffffff) + 0.5) * Side);
                int64 Loaded = 0;
                for (int32 Level = 0; Level < Cells[Index].Num(); ++Level)
                {
                    Loaded += Cells[Index][Level].InRange(P, C * double(1 << Level), R);
                }
                Stats.PeakLoadedActors = FMath::Max(Stats.PeakLoadedActors, int32(Loaded));
            }
            Density += Held > 0 ? Held / (Cells[Index][Stand].Count.Num() * Side * Side) : 0.0;
        }
        // Moving at Speed, the range's leading edge (2R wide) sweeps 2RV of ground each second.
        if (Problem.Speed > 0.0 && R > 0.0)
        {
            Stats.CellsPerSecond = 2.0 * R * Problem.Speed / (C * C);
            Stats.ActorsPerSecond = 2.0 * R * Problem.Speed * Density;
            Stats.SecondsToReach = R / Problem.Speed;
        }
        Facts.Add(TEXT("measured"), {N(Index), N(Stats.LoadedCells), FValue::Float(Stats.LoadedAreaRatio), FValue::Float(Stats.SecondsToReach)});
    }
}
} // namespace McpWorldPartitionAudit
