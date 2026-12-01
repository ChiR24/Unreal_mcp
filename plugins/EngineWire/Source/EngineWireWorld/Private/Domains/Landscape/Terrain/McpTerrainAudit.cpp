// Copyright (c) 2025 EngineWire Contributors
//
// audit_terrain's judgement on a height grid (McpTerrainCompile.h): slopes, drainage, flat pads, graded paths, and
// whether one place can be walked to from another without a step steeper than a grade.

#include "Domains/Landscape/Terrain/McpTerrainCompile.h"

namespace McpTerrainCompile
{
namespace
{
bool CellAt(const McpTerrainErosion::FGrid& Grid, const FPoint2& P, int32& OutIndex)
{
    const int32 X = FMath::RoundToInt(P.X), Y = FMath::RoundToInt(P.Y);
    OutIndex = Y * Grid.Width + X;
    return X >= 0 && Y >= 0 && X < Grid.Width && Y < Grid.Height;
}

double StepCm(const McpTerrainErosion::FGrid& Grid, int32 A, int32 B)
{
    return FMath::Sqrt(FMath::Square((A % Grid.Width - B % Grid.Width) * Grid.CellX) + FMath::Square((A / Grid.Width - B / Grid.Width) * Grid.CellY));
}

// A rise judged against a grade: rounding to the written height steps may add one step to any difference.
bool WithinGrade(double Rise, double RunCm, double MaxGrade, double QuantumCm)
{
    return RunCm <= 0.0 || FMath::Max(0.0, FMath::Abs(Rise) - QuantumCm) / RunCm <= MaxGrade + 1e-9;
}

FCheck JudgePad(const McpTerrainErosion::FGrid& Grid, const FBump& Pad, bool bHeightGiven, const FAuditSpec& Spec)
{
    FCheck Out;
    TArray<int32> Cells;
    const int32 R = FMath::CeilToInt(Pad.RadiusCells);
    for (int32 Y = FMath::FloorToInt(Pad.At.Y) - R; Y <= FMath::CeilToInt(Pad.At.Y) + R; ++Y)
    {
        for (int32 X = FMath::FloorToInt(Pad.At.X) - R; X <= FMath::CeilToInt(Pad.At.X) + R; ++X)
        {
            if (FVector2D::Distance(FVector2D(X, Y), FVector2D(Pad.At.X, Pad.At.Y)) > Pad.RadiusCells)
            {
                continue;
            }
            int32 Index = 0;
            Out.bInside &= CellAt(Grid, {static_cast<double>(X), static_cast<double>(Y)}, Index);
            if (Out.bInside)
            {
                Cells.Add(Index);
            }
        }
    }
    if (!Out.bInside || Cells.Num() == 0)
    {
        Out.bInside = false;
        return Out;
    }
    double Mean = 0.0;
    for (int32 Index : Cells)
    {
        Mean += Grid.Heights[Index] / Cells.Num();
    }
    Out.HeightCm = bHeightGiven ? Pad.HeightCm : Mean;
    for (int32 Index : Cells)
    {
        const double Deviation = FMath::Abs(Grid.Heights[Index] - Out.HeightCm);
        if (Deviation >= Out.Measured)
        {
            Out.Measured = Deviation;
            Out.Worst = {static_cast<double>(Index % Grid.Width), static_cast<double>(Index / Grid.Width)};
        }
    }
    Out.bPass = Out.Measured <= Spec.PadToleranceCm + Spec.QuantumCm + 1e-9;
    return Out;
}

FCheck JudgePath(const McpTerrainErosion::FGrid& Grid, const FLine& Path, const FAuditSpec& Spec)
{
    FCheck Out;
    double StepCells = 0.0;
    int32 Last = INDEX_NONE;
    Out.bPass = true;
    for (const FPoint2& Sample : Resample(Path.Points, StepCells))
    {
        int32 Index = 0;
        if (!CellAt(Grid, Sample, Index))
        {
            Out.bInside = Out.bPass = false;
            return Out;
        }
        if (Last != INDEX_NONE && Index != Last)
        {
            const double Rise = Grid.Heights[Index] - Grid.Heights[Last], Run = StepCm(Grid, Index, Last);
            if (FMath::Abs(Rise) / Run > Out.Measured)
            {
                Out.Measured = FMath::Abs(Rise) / Run;
                Out.Worst = Sample;
            }
            Out.bPass &= WithinGrade(Rise, Run, Path.MaxGrade, Spec.QuantumCm);
        }
        Last = Index;
    }
    return Out;
}

// Dijkstra over the 8-neighbour cells, a step allowed when no steeper than the grade; Measured is the walk in cells.
FCheck JudgeReach(const McpTerrainErosion::FGrid& Grid, const FReach& Reach, const FAuditSpec& Spec)
{
    FCheck Out;
    int32 From = 0, To = 0;
    if (!CellAt(Grid, Reach.From, From) || !CellAt(Grid, Reach.To, To))
    {
        Out.bInside = false;
        return Out;
    }
    TArray<double> Cost;
    Cost.Init(TNumericLimits<double>::Max(), Grid.Num());
    TArray<TPair<double, int32>> Heap;
    const auto Less = [](const TPair<double, int32>& A, const TPair<double, int32>& B) { return A.Key < B.Key; };
    Cost[From] = 0.0;
    Heap.HeapPush({0.0, From}, Less);
    while (Heap.Num() > 0)
    {
        TPair<double, int32> Top;
        Heap.HeapPop(Top, Less);
        if (Top.Key > Cost[Top.Value])
        {
            continue;
        }
        if (Top.Value == To)
        {
            break;
        }
        McpTerrainErosion::ForEachNeighbour(Grid, Top.Value, [&](int32 Next, int32)
        {
            const double Run = StepCm(Grid, Top.Value, Next);
            const double Walked = Top.Key + Run / FMath::Min(Grid.CellX, Grid.CellY);
            if (Walked < Cost[Next] && WithinGrade(Grid.Heights[Next] - Grid.Heights[Top.Value], Run, Reach.MaxGrade, Spec.QuantumCm))
            {
                Cost[Next] = Walked;
                Heap.HeapPush({Walked, Next}, Less);
            }
        });
    }
    Out.bPass = Cost[To] < TNumericLimits<double>::Max();
    Out.Measured = Out.bPass ? Cost[To] : 0.0;
    Out.Worst = Reach.To;
    return Out;
}
} // namespace

FAudit Audit(const McpTerrainErosion::FGrid& Grid, const FAuditSpec& Spec)
{
    FAudit Out;
    Out.SlopeBins.Init(0, 9);
    const int32 W = Grid.Width, H = Grid.Height;
    int32 Walkable = 0;
    for (int32 Y = 0; Y < H; ++Y)
    {
        for (int32 X = 0; X < W; ++X)
        {
            // Central differences, one-sided on the border.
            const int32 X0 = FMath::Max(0, X - 1), X1 = FMath::Min(W - 1, X + 1), Y0 = FMath::Max(0, Y - 1), Y1 = FMath::Min(H - 1, Y + 1);
            const double DX = X1 > X0 ? (Grid.Heights[Y * W + X1] - Grid.Heights[Y * W + X0]) / ((X1 - X0) * Grid.CellX) : 0.0;
            const double DY = Y1 > Y0 ? (Grid.Heights[Y1 * W + X] - Grid.Heights[Y0 * W + X]) / ((Y1 - Y0) * Grid.CellY) : 0.0;
            const double Deg = FMath::RadiansToDegrees(FMath::Atan(FMath::Sqrt(DX * DX + DY * DY)));
            ++Out.SlopeBins[FMath::Clamp(FMath::FloorToInt(Deg / 10.0), 0, 8)];
            Walkable += Deg <= Spec.WalkableDeg ? 1 : 0;
            Out.MaxSlopeDeg = FMath::Max(Out.MaxSlopeDeg, Deg);
        }
    }
    Out.WalkableShare = Grid.Num() > 0 ? static_cast<double>(Walkable) / Grid.Num() : 0.0;
    Out.Undrained = McpTerrainErosion::Undrained(Grid);
    Out.Failed += Spec.bRequireDrainage && Out.Undrained > 0 ? 1 : 0;
    for (int32 Index = 0; Index < Spec.Pads.Num(); ++Index)
    {
        Out.Pads.Add(JudgePad(Grid, Spec.Pads[Index], Spec.PadHeightGiven.IsValidIndex(Index) && Spec.PadHeightGiven[Index], Spec));
    }
    for (const FLine& Path : Spec.Paths)
    {
        Out.Paths.Add(JudgePath(Grid, Path, Spec));
    }
    for (const FReach& Reach : Spec.Reach)
    {
        Out.Reach.Add(JudgeReach(Grid, Reach, Spec));
    }
    if (Spec.bTiles)
    {
        // The map on its own (kit shapes, shared corners agreed) and every tile corner on the grid at its level.
        Out.TileJudgement = McpTerrainTiles::Check(Spec.Tiles, Grid.Heights, W, H);
        Out.Tiles.bInside = Out.TileJudgement.Corners > 0;
        Out.Tiles.Measured = Out.TileJudgement.WorstCm;
        Out.Tiles.Worst = {Out.TileJudgement.WorstX, Out.TileJudgement.WorstY};
        Out.Tiles.bPass = Out.TileJudgement.Mismatched == 0 && Out.TileJudgement.WorstCm <= Spec.TileToleranceCm + Spec.QuantumCm;
        Out.Inconclusive += Out.Tiles.bInside ? 0 : 1;
        Out.Failed += Out.Tiles.bInside && !Out.Tiles.bPass ? 1 : 0;
    }
    for (const TArray<FCheck>* Checks : {&Out.Pads, &Out.Paths, &Out.Reach})
    {
        for (const FCheck& Check : *Checks)
        {
            Out.Inconclusive += Check.bInside ? 0 : 1;
            Out.Failed += Check.bInside && !Check.bPass ? 1 : 0;
        }
    }
    return Out;
}
} // namespace McpTerrainCompile
