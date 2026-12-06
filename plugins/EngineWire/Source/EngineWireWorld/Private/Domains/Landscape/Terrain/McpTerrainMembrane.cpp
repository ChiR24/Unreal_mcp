// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Landscape/Terrain/McpTerrainCompile.h"

namespace McpTerrainCompile
{
namespace
{
// A level of the solve: targets and weights (soft), hard cells and their heights, and the heights being solved.
struct FLevel
{
    int32 W = 0;
    int32 H = 0;
    TArray<double> Target, Weight, Fixed, Z;
    TArray<uint8> Hard;
};

double Bump(double T) { return T >= 1.0 ? 0.0 : FMath::Square(1.0 - T * T); }

double DistanceToLine(const FPoint2& P, const TArray<FPoint2>& Points, double& OutAlong)
{
    double Best = TNumericLimits<double>::Max(), Walked = 0.0;
    OutAlong = 0.0;
    for (int32 Index = 0; Index + 1 < Points.Num() || (Index == 0 && Points.Num() == 1); ++Index)
    {
        const FVector2D A(Points[Index].X, Points[Index].Y), B = Points.Num() == 1 ? A : FVector2D(Points[Index + 1].X, Points[Index + 1].Y);
        const FVector2D AB = B - A;
        const double T = AB.SizeSquared() > 1e-12 ? FMath::Clamp(FVector2D::DotProduct(FVector2D(P.X, P.Y) - A, AB) / AB.SizeSquared(), 0.0, 1.0) : 0.0;
        const double D = FVector2D::Distance(FVector2D(P.X, P.Y), A + AB * T);
        if (D < Best)
        {
            Best = D;
            OutAlong = Walked + T * AB.Size();
        }
        Walked += AB.Size();
    }
    return Best;
}

// Gauss-Seidel with over-relaxation on min sum W (h - T)^2 + |grad h|^2, hard cells held.
void Sweep(FLevel& L, int32 Sweeps)
{
    for (int32 Pass = 0; Pass < Sweeps; ++Pass)
    {
        for (int32 Y = 0; Y < L.H; ++Y)
        {
            for (int32 X = 0; X < L.W; ++X)
            {
                const int32 I = Y * L.W + X;
                if (L.Hard[I])
                {
                    continue;
                }
                double Sum = 0.0;
                int32 Count = 0;
                if (X > 0) { Sum += L.Z[I - 1]; ++Count; }
                if (X + 1 < L.W) { Sum += L.Z[I + 1]; ++Count; }
                if (Y > 0) { Sum += L.Z[I - L.W]; ++Count; }
                if (Y + 1 < L.H) { Sum += L.Z[I + L.W]; ++Count; }
                const double Solved = (L.Weight[I] * L.Target[I] + Sum) / (L.Weight[I] + Count);
                L.Z[I] += 1.8 * (Solved - L.Z[I]);
            }
        }
    }
}

FLevel Coarsen(const FLevel& Fine)
{
    FLevel C;
    C.W = FMath::Max(1, (Fine.W + 1) / 2);
    C.H = FMath::Max(1, (Fine.H + 1) / 2);
    const int32 N = C.W * C.H;
    C.Target.Init(0.0, N); C.Weight.Init(0.0, N); C.Fixed.Init(0.0, N); C.Z.Init(0.0, N); C.Hard.Init(0, N);
    TArray<double> HardSum, Count;
    HardSum.Init(0.0, N); Count.Init(0.0, N);
    TArray<int32> HardCount;
    HardCount.Init(0, N);
    for (int32 I = 0; I < Fine.W * Fine.H; ++I)
    {
        const int32 J = ((I / Fine.W) / 2) * C.W + (I % Fine.W) / 2;
        C.Target[J] += Fine.Target[I] * Fine.Weight[I];
        C.Weight[J] += Fine.Weight[I];
        Count[J] += 1.0;
        if (Fine.Hard[I])
        {
            HardSum[J] += Fine.Fixed[I];
            ++HardCount[J];
        }
    }
    for (int32 J = 0; J < N; ++J)
    {
        // A coarse weight sums its fine cells' (the stiffness scales with area), the target their weighted mean.
        C.Target[J] = C.Weight[J] > 0.0 ? C.Target[J] / C.Weight[J] : 0.0;
        C.Hard[J] = HardCount[J] > 0 ? 1 : 0;
        C.Fixed[J] = HardCount[J] > 0 ? HardSum[J] / HardCount[J] : 0.0;
        C.Z[J] = C.Hard[J] ? C.Fixed[J] : C.Target[J];
    }
    return C;
}

void Solve(FLevel& L, int32& OutSweeps)
{
    if (L.W > 16 && L.H > 16)
    {
        FLevel C = Coarsen(L);
        Solve(C, OutSweeps);
        for (int32 Y = 0; Y < L.H; ++Y)
        {
            for (int32 X = 0; X < L.W; ++X)
            {
                const int32 I = Y * L.W + X;
                const double CX = FMath::Min((X - 0.5) / 2.0, C.W - 1.0), CY = FMath::Min((Y - 0.5) / 2.0, C.H - 1.0);
                const int32 X0 = FMath::Clamp(FMath::FloorToInt(CX), 0, C.W - 1), Y0 = FMath::Clamp(FMath::FloorToInt(CY), 0, C.H - 1);
                const int32 X1 = FMath::Min(X0 + 1, C.W - 1), Y1 = FMath::Min(Y0 + 1, C.H - 1);
                const double FX = FMath::Clamp(CX - X0, 0.0, 1.0), FY = FMath::Clamp(CY - Y0, 0.0, 1.0);
                const double Up = FMath::Lerp(FMath::Lerp(C.Z[Y0 * C.W + X0], C.Z[Y0 * C.W + X1], FX), FMath::Lerp(C.Z[Y1 * C.W + X0], C.Z[Y1 * C.W + X1], FX), FY);
                L.Z[I] = L.Hard[I] ? L.Fixed[I] : Up;
            }
        }
        Sweep(L, 40);
        OutSweeps += 40;
        return;
    }
    Sweep(L, 400);
    OutSweeps += 400;
}
} // namespace

FSurface Shape(const FSpec& Spec)
{
    FSurface Out;
    FLevel L;
    L.W = Spec.Width;
    L.H = Spec.Height;
    const int32 N = L.W * L.H;
    const bool bStart = Spec.Start.Num() == N;
    L.Target.Init(0.0, N); L.Weight.Init(0.002, N); L.Fixed.Init(0.0, N); L.Z.Init(0.0, N); L.Hard.Init(0, N);
    for (int32 I = 0; I < N; ++I)
    {
        const FPoint2 P{static_cast<double>(I % L.W), static_cast<double>(I / L.W)};
        const double Existing = bStart ? Spec.Start[I] : Spec.BaseCm;
        const bool bTiled = Spec.TileTargets.Num() == N;
        const double Ground = bTiled ? Spec.TileTargets[I] : Existing;
        L.Target[I] = Ground;
        L.Weight[I] = bTiled ? Spec.TileWeight : 0.002;
        // The strongest landform over a cell sets its target: summit, crest or floor, in a smooth bump across its width.
        double Strongest = 0.0;
        const auto Offer = [&](double Profile, double HeightCm)
        {
            if (Profile > Strongest)
            {
                Strongest = Profile;
                L.Target[I] = Ground + (HeightCm - Ground) * Profile;
                L.Weight[I] = FMath::Max(L.Weight[I], 0.002 + 0.5 * Profile);
            }
        };
        for (const FBump& Peak : Spec.Peaks)
        {
            Offer(Bump(FVector2D::Distance(FVector2D(P.X, P.Y), FVector2D(Peak.At.X, Peak.At.Y)) / Peak.RadiusCells), Peak.HeightCm);
        }
        double Along = 0.0;
        for (const FLine& Ridge : Spec.Ridges)
        {
            Offer(Bump(DistanceToLine(P, Ridge.Points, Along) / (0.5 * Ridge.WidthCells)), Ridge.HeightCm);
        }
        for (const FLine& Valley : Spec.Valleys)
        {
            Offer(Bump(DistanceToLine(P, Valley.Points, Along) / (0.5 * Valley.WidthCells)), Valley.HeightCm);
        }
        for (const FBump& Pad : Spec.Pads)
        {
            if (FVector2D::Distance(FVector2D(P.X, P.Y), FVector2D(Pad.At.X, Pad.At.Y)) <= Pad.RadiusCells)
            {
                L.Hard[I] = 1;
                L.Fixed[I] = Pad.HeightCm;
            }
        }
        // A region of a larger landscape keeps its border, so the result joins the ground round it.
        if (Spec.bHoldBorder && !L.Hard[I] && (P.X == 0 || P.Y == 0 || P.X == L.W - 1 || P.Y == L.H - 1))
        {
            L.Hard[I] = 3;
            L.Fixed[I] = Spec.Border.Num() == N ? Spec.Border[I] : Existing;
        }
        L.Z[I] = L.Hard[I] ? L.Fixed[I] : Ground;
    }
    Solve(L, Out.MembraneSweeps);
    // Each path: its heights read off the membrane every cell along it, grade-limited, and its tread made hard at them.
    for (const FLine& Path : Spec.Paths)
    {
        double StepCells = 0.0;
        const TArray<FPoint2> Samples = Resample(Path.Points, StepCells);
        TArray<double> Along;
        for (const FPoint2& S : Samples)
        {
            const int32 X = FMath::Clamp(FMath::RoundToInt(S.X), 0, L.W - 1), Y = FMath::Clamp(FMath::RoundToInt(S.Y), 0, L.H - 1);
            Along.Add(L.Hard[Y * L.W + X] ? L.Fixed[Y * L.W + X] : L.Z[Y * L.W + X]);
        }
        const TArray<double> Graded = GradeProfile(Along, StepCells * Spec.CellCm, Path.MaxGrade);
        // Each tread cell takes the graded height at its own place along the path (its projection onto the line): a
        // continuous function of that place, which moves no faster than the cell does, so no two tread cells differ by
        // more than the grade over the distance between them.
        TSet<int32> Tread;
        const double Half = 0.5 * Path.WidthCells;
        for (const FPoint2& S : Samples)
        {
            for (int32 Y = FMath::Max(0, FMath::FloorToInt(S.Y - Half)); Y <= FMath::Min(L.H - 1, FMath::CeilToInt(S.Y + Half)); ++Y)
            {
                for (int32 X = FMath::Max(0, FMath::FloorToInt(S.X - Half)); X <= FMath::Min(L.W - 1, FMath::CeilToInt(S.X + Half)); ++X)
                {
                    Tread.Add(Y * L.W + X);
                }
            }
        }
        // A pad crossed by a path stays the pad (the plot is flat, and the path reaches it at its floor's height), and so does a
        // held border.
        for (int32 Cell : Tread)
        {
            double At = 0.0;
            const FPoint2 P{static_cast<double>(Cell % L.W), static_cast<double>(Cell / L.W)};
            if (L.Hard[Cell] == 1 || L.Hard[Cell] == 3 || DistanceToLine(P, Path.Points, At) > Half)
            {
                continue;
            }
            const double T = StepCells > 0.0 ? FMath::Clamp(At / StepCells, 0.0, Graded.Num() - 1.0) : 0.0;
            const int32 T0 = FMath::FloorToInt(T), T1 = FMath::Min(T0 + 1, Graded.Num() - 1);
            L.Hard[Cell] = 2;
            L.Fixed[Cell] = L.Z[Cell] = FMath::Lerp(Graded[T0], Graded[T1], T - T0);
        }
    }
    Solve(L, Out.MembraneSweeps);
    Out.Grid.Width = L.W;
    Out.Grid.Height = L.H;
    Out.Grid.CellX = Out.Grid.CellY = Spec.CellCm;
    Out.Grid.Heights = L.Z;
    Out.Hard = L.Hard;
    Out.HardHeight = L.Fixed;
    if (Spec.RoughnessCm > 0.0)
    {
        const TArray<double> Away = HardDistance(Out);
        for (int32 I = 0; I < N; ++I)
        {
            const double Mask = FMath::SmoothStep(0.0, FMath::Max(Spec.BlendCells, 1.0), Away[I]);
            Out.Grid.Heights[I] += Spec.RoughnessCm * Mask * Noise(I % L.W, I / L.W, Spec.FeatureCells, Spec.Seed);
        }
    }
    return Out;
}
} // namespace McpTerrainCompile
