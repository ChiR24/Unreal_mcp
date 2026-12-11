// Copyright (c) 2025 EngineWire Contributors
//
// The proof of the fire's arrival times over a box of weather (McpFire.h). For a sub-box, every step's rate is
// enclosed by the model in outward-rounded interval arithmetic; the least travel time with every rate at its upper
// bound (summed rounding down) is at or below the arrival any weather in the sub-box gives, and with every rate at its
// lower bound (rounding up) at or above it, because the least travel time can only grow when a step's time grows.
// The union over sub-boxes that cover the box bounds every weather in it. Sub-boxes are cut in two, across the axis
// widest against its own range, the sub-box whose enclosure of the focus cells is relatively widest first, until every
// one is within Tolerance or MaxBoxes are made (Moore-Skelboe style refinement). Sampled weathers (the box's corners,
// its centre and seeded random points) are run as points: their arrivals give the range actually seen, and each must
// lie inside the proof.

#include "Fire/McpFire.h"

#include "Math/RandomStream.h"

namespace McpFire
{
namespace
{
struct FLeaf
{
    FWeatherBox Box;
    TArray<double> Lo, Hi;
    double Width = 0.0;
};

/** The relative width of a leaf's enclosure over the cells that matter: unbounded where one end is reached and the
 *  other is not. */
double WidthOf(const FLeaf& L, const TArray<int32>& Focus)
{
    double Worst = 0.0;
    auto Of = [&L, &Worst](int32 C) {
        if (L.Lo[C] >= Never)
        {
            return;
        }
        Worst = L.Hi[C] >= Never ? HUGE_VAL : FMath::Max(Worst, (L.Hi[C] - L.Lo[C]) / FMath::Max(L.Hi[C], 1e-9));
    };
    if (Focus.Num() > 0)
    {
        for (const int32 C : Focus)
        {
            Of(C);
        }
    }
    else
    {
        for (int32 C = 0; C < L.Lo.Num(); ++C)
        {
            Of(C);
        }
    }
    return Worst;
}

void Evaluate(const FGrid& G, FLeaf& L, const TArray<int32>& Focus)
{
    TArray<double> RLo, RHi;
    BoxRates(G, BoxWeather(L.Box), RLo, RHi);
    Arrivals(G, RHi, ERound::Down, L.Lo);
    Arrivals(G, RLo, ERound::Up, L.Hi);
    L.Width = WidthOf(L, Focus);
}
} // namespace

FBounds Prove(const FGrid& G, const FWeatherBox& Box, const TArray<int32>& Focus, int32 MaxBoxes, double Tolerance, int32 MaxSamples)
{
    TArray<int32> Axes;
    for (int32 A = 0; A < AxisCount; ++A)
    {
        if (Box.Hi[A] > Box.Lo[A])
        {
            Axes.Add(A);
        }
    }
    TArray<FLeaf> Leaves;
    Leaves.AddDefaulted();
    Leaves[0].Box = Box;
    Evaluate(G, Leaves[0], Focus);
    while (Leaves.Num() < FMath::Max(1, MaxBoxes) && Axes.Num() > 0)
    {
        int32 Pick = 0;
        for (int32 I = 1; I < Leaves.Num(); ++I)
        {
            Pick = Leaves[I].Width > Leaves[Pick].Width ? I : Pick;
        }
        if (Leaves[Pick].Width <= Tolerance)
        {
            break;
        }
        int32 Cut = Axes[0];
        for (const int32 A : Axes)
        {
            const auto Share = [&](int32 X) { return (Leaves[Pick].Box.Hi[X] - Leaves[Pick].Box.Lo[X]) / (Box.Hi[X] - Box.Lo[X]); };
            Cut = Share(A) > Share(Cut) ? A : Cut;
        }
        FLeaf Upper = Leaves[Pick];
        const double Mid = 0.5 * (Leaves[Pick].Box.Lo[Cut] + Leaves[Pick].Box.Hi[Cut]);
        Leaves[Pick].Box.Hi[Cut] = Mid, Upper.Box.Lo[Cut] = Mid;
        Evaluate(G, Leaves[Pick], Focus);
        Evaluate(G, Upper, Focus);
        Leaves.Add(MoveTemp(Upper));
    }
    FBounds Out;
    const int32 N = G.Num();
    Out.Lo.Init(Never, N), Out.Hi.Init(0.0, N);
    for (const FLeaf& L : Leaves)
    {
        for (int32 C = 0; C < N; ++C)
        {
            Out.Lo[C] = FMath::Min(Out.Lo[C], L.Lo[C]), Out.Hi[C] = FMath::Max(Out.Hi[C], L.Hi[C]);
        }
        Out.WorstWidth = FMath::Max(Out.WorstWidth, L.Width);
    }
    Out.Boxes = Leaves.Num();
    // the sampled weathers: every corner (while there are at most 64), the centre, then seeded random points
    Out.SeenLo.Init(Never, N), Out.SeenHi.Init(0.0, N);
    TArray<TArray<double>> Points;
    const int32 Corners = Axes.Num() <= 6 ? 1 << Axes.Num() : 0;
    for (int32 Mask = 0; Mask < Corners && Points.Num() < MaxSamples; ++Mask)
    {
        TArray<double>& P = Points.AddDefaulted_GetRef();
        P.SetNum(AxisCount);
        for (int32 A = 0; A < AxisCount; ++A)
        {
            const int32 Bit = Axes.IndexOfByKey(A);
            P[A] = Bit != INDEX_NONE && (Mask >> Bit) & 1 ? Box.Hi[A] : Box.Lo[A];
        }
    }
    FRandomStream Stream(1972);
    for (int32 S = 0; Points.Num() < FMath::Max(1, MaxSamples); ++S)
    {
        TArray<double>& P = Points.AddDefaulted_GetRef();
        P.SetNum(AxisCount);
        for (int32 A = 0; A < AxisCount; ++A)
        {
            P[A] = S == 0 ? 0.5 * (Box.Lo[A] + Box.Hi[A]) : FMath::Lerp(Box.Lo[A], Box.Hi[A], Stream.GetFraction());
        }
    }
    TArray<double> Rate, T;
    for (const TArray<double>& P : Points)
    {
        PointRates(G, PointWeather(P.GetData()), Rate);
        Arrivals(G, Rate, ERound::Nearest, T);
        for (int32 C = 0; C < N; ++C)
        {
            Out.SeenLo[C] = FMath::Min(Out.SeenLo[C], T[C]), Out.SeenHi[C] = FMath::Max(Out.SeenHi[C], T[C]);
            Out.Outside += T[C] < Out.Lo[C] || T[C] > Out.Hi[C] ? 1 : 0;
        }
    }
    Out.Samples = Points.Num();
    return Out;
}
} // namespace McpFire
