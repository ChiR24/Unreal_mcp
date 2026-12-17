// Copyright (c) 2025 EngineWire Contributors
//
// The fuel grid's ground and steps (McpFire.h), the rates along every step under a weather or a box of weather, and
// the least travel time over the steps (Dijkstra with a binary heap; every step's time is positive, so each cell is
// settled once at its least arrival).

#include "Fire/McpFire.h"

namespace McpFire
{
const TCHAR* AxisName(int32 Axis)
{
    static const TCHAR* const Names[AxisCount] = {TEXT("oneHourPct"), TEXT("tenHourPct"), TEXT("hundredHourPct"), TEXT("liveHerbPct"), TEXT("liveWoodyPct"), TEXT("windMs"), TEXT("windTowardDeg")};
    return Axis >= 0 && Axis < AxisCount ? Names[Axis] : TEXT("");
}

TWeather<double> PointWeather(const double V[AxisCount])
{
    TWeather<double> W;
    W.M1 = V[AxisM1], W.M10 = V[AxisM10], W.M100 = V[AxisM100], W.Herb = V[AxisHerb], W.Woody = V[AxisWoody];
    W.Wind = V[AxisWind] * FtMinPerMs;
    const double Rad = FMath::DegreesToRadians(V[AxisToward]);
    W.ToX = FMath::Cos(Rad), W.ToY = FMath::Sin(Rad);
    return W;
}

TWeather<FInterval> BoxWeather(const FWeatherBox& Box)
{
    TWeather<FInterval> W;
    W.M1 = FInterval(Box.Lo[AxisM1], Box.Hi[AxisM1]), W.M10 = FInterval(Box.Lo[AxisM10], Box.Hi[AxisM10]), W.M100 = FInterval(Box.Lo[AxisM100], Box.Hi[AxisM100]);
    W.Herb = FInterval(Box.Lo[AxisHerb], Box.Hi[AxisHerb]), W.Woody = FInterval(Box.Lo[AxisWoody], Box.Hi[AxisWoody]);
    W.Wind = FInterval(Box.Lo[AxisWind], Box.Hi[AxisWind]) * FInterval(FtMinPerMs);
    const FInterval Rad = FInterval(Box.Lo[AxisToward], Box.Hi[AxisToward]) * FInterval(McpValidated::Down(McpValidated::Pi / 180.0), McpValidated::Up(McpValidated::Pi / 180.0));
    W.ToX = McpValidated::Cos(Rad), W.ToY = McpValidated::Sin(Rad);
    return W;
}

int32 FGrid::CellAt(double X, double Y) const
{
    // compared as doubles: a point far outside the region (or not a number) never reaches an integer conversion
    const double Fx = FMath::RoundToDouble((X - Origin.X) / CellCm), Fy = FMath::RoundToDouble((Y - Origin.Y) / CellCm);
    return Fx >= 0.0 && Fy >= 0.0 && Fx < Nx && Fy < Ny ? static_cast<int32>(Fy) * Nx + static_cast<int32>(Fx) : -1;
}

void Connect(FGrid& G)
{
    const int32 N = G.Num();
    G.Ground.SetNum(N);
    G.Nb.Init(-1, N * Dirs);
    G.HalfFt.Init(0.0, N * Dirs);
    G.Ex.Init(0.0, N * Dirs), G.Ey.Init(0.0, N * Dirs), G.Ez.Init(0.0, N * Dirs);
    auto Has = [&G](int32 Ix, int32 Iy) { return Ix >= 0 && Iy >= 0 && Ix < G.Nx && Iy < G.Ny && !FMath::IsNaN(G.Z[Iy * G.Nx + Ix]); };
    // a neighbour of the same ground: burnable, and no steeper from Here than a step may climb (a wall, a roof or a
    // prop met by the trace is no slope of the ground beside it)
    auto Kin = [&G, &Has](int32 Ix, int32 Iy, double Here) {
        return Has(Ix, Iy) && G.Fuel[Iy * G.Nx + Ix] >= 0 && FMath::Abs(G.Z[Iy * G.Nx + Ix] - Here) <= G.MaxSlope * G.CellCm;
    };
    // the slope along one axis: central where both sides are of the same ground, else the side that is
    auto Slope = [&G, &Kin](int32 Ix, int32 Iy, int32 Dx, int32 Dy) {
        const double Here = G.Z[Iy * G.Nx + Ix];
        const bool bAhead = Kin(Ix + Dx, Iy + Dy, Here), bBehind = Kin(Ix - Dx, Iy - Dy, Here);
        const double Ahead = bAhead ? G.Z[(Iy + Dy) * G.Nx + Ix + Dx] : Here, Behind = bBehind ? G.Z[(Iy - Dy) * G.Nx + Ix - Dx] : Here;
        const int32 Span = (bAhead ? 1 : 0) + (bBehind ? 1 : 0);
        return Span > 0 ? (Ahead - Behind) / (Span * G.CellCm) : 0.0;
    };
    for (int32 C = 0; C < N; ++C)
    {
        const int32 Ix = C % G.Nx, Iy = C / G.Nx;
        TGround<double>& Gr = G.Ground[C];
        Gr = TGround<double>();
        if (G.Fuel[C] < 0)
        {
            continue;
        }
        Gr.Gx = Slope(Ix, Iy, 1, 0), Gr.Gy = Slope(Ix, Iy, 0, 1);
        const double Tan2 = Gr.Gx * Gr.Gx + Gr.Gy * Gr.Gy;
        Gr.PhiS = G.Beds[G.Fuel[C]].PhiSCoef * Tan2;
        const double Len = FMath::Sqrt(Tan2 + Tan2 * Tan2);
        if (Len > 0.0)
        {
            Gr.Ux = Gr.Gx / Len, Gr.Uy = Gr.Gy / Len, Gr.Uz = Tan2 / Len;
        }
        for (int32 K = 0; K < Dirs; ++K)
        {
            const int32 I = C * Dirs + K;
            const double Sx = StepX[K], Sy = StepY[K], Sz = Sx * Gr.Gx + Sy * Gr.Gy;
            const double L = FMath::Sqrt(Sx * Sx + Sy * Sy + Sz * Sz);
            G.Ex[I] = Sx / L, G.Ey[I] = Sy / L, G.Ez[I] = Sz / L;
            const int32 Jx = Ix + StepX[K], Jy = Iy + StepY[K];
            if (!Has(Jx, Jy) || G.Fuel[Jy * G.Nx + Jx] < 0)
            {
                continue;
            }
            const int32 J = Jy * G.Nx + Jx;
            const double Run = G.CellCm * FMath::Sqrt(Sx * Sx + Sy * Sy), Rise = G.Z[J] - G.Z[C];
            if (FMath::Abs(Rise) > G.MaxSlope * Run)
            {
                continue;
            }
            G.Nb[I] = J;
            G.HalfFt[I] = 0.5 * FMath::Sqrt(Run * Run + Rise * Rise) / CmPerFt;
        }
    }
}

namespace
{
template <typename T> void RatesOf(const FGrid& G, const TWeather<T>& W, TFunctionRef<void(int32, const T&)> Put)
{
    TArray<TFuelState<T>> States;
    for (const FFuelBed& Bed : G.Beds)
    {
        States.Add(FuelState(Bed, W));
    }
    for (int32 C = 0; C < G.Num(); ++C)
    {
        if (G.Fuel[C] < 0)
        {
            continue;
        }
        const FFuelBed& Bed = G.Beds[G.Fuel[C]];
        const TGround<double>& Gd = G.Ground[C];
        TGround<T> Gr;
        Gr.Gx = T(Gd.Gx), Gr.Gy = T(Gd.Gy), Gr.PhiS = T(Gd.PhiS), Gr.Ux = T(Gd.Ux), Gr.Uy = T(Gd.Uy), Gr.Uz = T(Gd.Uz);
        const T B(Bed.B), CoverF(Bed.C / Bed.F), InvB(1.0 / Bed.B), FoverC(Bed.F / Bed.C);
        // the cell's head (its wind and slope factors and ellipse) once; each direction only reads it
        const THead<T> Head = HeadOf(States[G.Fuel[C]], B, CoverF, InvB, FoverC, W.ToX, W.ToY, Gr);
        for (int32 K = 0; K < Dirs; ++K)
        {
            const int32 I = C * Dirs + K;
            Put(I, RateAlong(States[G.Fuel[C]], Head, T(G.Ex[I]), T(G.Ey[I]), T(G.Ez[I])));
        }
    }
}
} // namespace

void PointRates(const FGrid& G, const TWeather<double>& W, TArray<double>& Rate)
{
    Rate.Init(0.0, G.Num() * Dirs);
    RatesOf<double>(G, W, [&Rate](int32 I, const double& R) { Rate[I] = R; });
}

void BoxRates(const FGrid& G, const TWeather<FInterval>& W, TArray<double>& Lo, TArray<double>& Hi)
{
    Lo.Init(0.0, G.Num() * Dirs), Hi.Init(0.0, G.Num() * Dirs);
    RatesOf<FInterval>(G, W, [&Lo, &Hi](int32 I, const FInterval& R) {
        // an enclosure that lost its finiteness (a zero divisor) proves nothing either way
        Lo[I] = R.IsFinite() ? FMath::Max(0.0, R.Lo) : 0.0, Hi[I] = R.IsFinite() ? R.Hi : HUGE_VAL;
    });
}

void Arrivals(const FGrid& G, const TArray<double>& Rate, ERound Round, TArray<double>& Out)
{
    Out.Init(Never, G.Num());
    auto Step = [Round](double X) { return Round == ERound::Down ? McpValidated::Down(X) : Round == ERound::Up ? McpValidated::Up(X) : X; };
    TArray<TPair<double, int32>> Heap;
    auto Less = [](const TPair<double, int32>& A, const TPair<double, int32>& B) { return A.Key < B.Key; };
    for (const int32 C : G.Ignitions)
    {
        Out[C] = 0.0;
        Heap.HeapPush(TPair<double, int32>(0.0, C), Less);
    }
    while (Heap.Num() > 0)
    {
        TPair<double, int32> Top;
        Heap.HeapPop(Top, Less);
        const int32 C = Top.Value;
        if (Top.Key > Out[C])
        {
            continue;
        }
        for (int32 K = 0; K < Dirs; ++K)
        {
            const int32 I = C * Dirs + K, J = G.Nb[I];
            if (J < 0 || Rate[I] <= NoRate || Rate[J * Dirs + K] <= NoRate)
            {
                continue;
            }
            // half the step at this cell's rate, half at the next one's, along the same direction
            const double Cost = Step(G.HalfFt[I] * Step(Step(1.0 / Rate[I]) + Step(1.0 / Rate[J * Dirs + K])));
            const double At = Step(Out[C] + Cost);
            if (At < Out[J])
            {
                Out[J] = At;
                Heap.HeapPush(TPair<double, int32>(At, J), Less);
            }
        }
    }
}
} // namespace McpFire
