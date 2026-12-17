// Copyright (c) 2025 EngineWire Contributors
//
// The proof of the fire's arrival times over a box of weather (McpFire.h). For a sub-box, every step's rate is
// enclosed by the model in outward-rounded interval arithmetic; the least travel time with every rate at its upper
// bound (summed rounding down) is at or below the arrival any weather in the sub-box gives, and with every rate at its
// lower bound (rounding up) at or above it, because the least travel time can only grow when a step's time grows.
// The union over sub-boxes that cover the box bounds every weather in it. Sub-boxes are cut in two, across the axis
// widest against its own range, the sub-box whose enclosure of the focus cells is relatively widest first, until every
// one is within Tolerance, MaxBoxes are made or the deadline passes (Moore-Skelboe style refinement). A focus cell the
// fastest rates of a sub-box reach and its slowest do not has no finite width; when the sub-box's wettest weather (the
// model's rate falls as any moisture rises) leaves it unreached too, some weather in the sub-box truly never brings the
// fire there, no cut can bound it, and it is settled instead of cut for. Sampled weathers (the box's centre, its
// corners and seeded random points) are run as points first: their arrivals give the range actually seen, and each
// must lie inside the proof.

#include "Fire/McpFire.h"

#include "Math/RandomStream.h"
#include "McpPhysicsLatent.h"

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

/** Each focus cell (every cell when there is no focus). */
template <typename TFn> void ForFocus(int32 Cells, const TArray<int32>& Focus, TFn&& Fn)
{
    if (Focus.Num() > 0)
    {
        for (const int32 C : Focus)
        {
            Fn(C);
        }
        return;
    }
    for (int32 C = 0; C < Cells; ++C)
    {
        Fn(C);
    }
}

/** The leaf's enclosure, and its relative width over the focus cells: unbounded where one end is reached and the
 *  other is not, unless the leaf's wettest weather leaves the cell unreached (then settled: no cut can bound it). */
void Evaluate(const FGrid& G, FLeaf& L, const TArray<int32>& Focus)
{
    TArray<double> RLo, RHi, Wet;
    BoxRates(G, BoxWeather(L.Box), RLo, RHi);
    Arrivals(G, RHi, ERound::Down, L.Lo);
    Arrivals(G, RLo, ERound::Up, L.Hi);
    L.Width = 0.0;
    ForFocus(G.Num(), Focus, [&](int32 C) {
        if (L.Lo[C] >= Never)
        {
            return;
        }
        if (L.Hi[C] < Never)
        {
            L.Width = FMath::Max(L.Width, (L.Hi[C] - L.Lo[C]) / FMath::Max(L.Hi[C], 1e-9));
            return;
        }
        if (Wet.Num() == 0)
        {
            double V[AxisCount];
            for (int32 A = 0; A < AxisCount; ++A)
            {
                V[A] = A <= AxisWoody ? L.Box.Hi[A] : 0.5 * (L.Box.Lo[A] + L.Box.Hi[A]);
            }
            TArray<double> Rate;
            PointRates(G, PointWeather(V), Rate);
            Arrivals(G, Rate, ERound::Nearest, Wet);
        }
        L.Width = Wet[C] >= Never ? L.Width : HUGE_VAL;
    });
}
} // namespace

FBounds Prove(const FGrid& G, const FWeatherBox& Box, const TArray<int32>& Focus, int32 MaxBoxes, double Tolerance, int32 MaxSamples, const McpPhysicsLatent::FDeadline& Deadline)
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
    // the sampled weathers: the centre, every corner (while there are at most 64), then seeded random points; the
    // centre whatever the deadline, the rest while it has not passed
    FBounds Out;
    const int32 N = G.Num();
    Out.SeenLo.Init(Never, N), Out.SeenHi.Init(0.0, N);
    const int32 Corners = Axes.Num() <= 6 ? 1 << Axes.Num() : 0;
    FRandomStream Stream(1972);
    TArray<double> Rate, T;
    for (int32 S = 0; S < FMath::Max(1, MaxSamples) && (S == 0 || !Deadline.Passed()); ++S)
    {
        double P[AxisCount];
        for (int32 A = 0; A < AxisCount; ++A)
        {
            const int32 Bit = Axes.IndexOfByKey(A);
            P[A] = S == 0                ? 0.5 * (Box.Lo[A] + Box.Hi[A])
                   : S <= Corners        ? (Bit != INDEX_NONE && ((S - 1) >> Bit) & 1 ? Box.Hi[A] : Box.Lo[A])
                                         : FMath::Lerp(Box.Lo[A], Box.Hi[A], Stream.GetFraction());
        }
        PointRates(G, PointWeather(P), Rate);
        Arrivals(G, Rate, ERound::Nearest, T);
        for (int32 C = 0; C < N; ++C)
        {
            Out.SeenLo[C] = FMath::Min(Out.SeenLo[C], T[C]), Out.SeenHi[C] = FMath::Max(Out.SeenHi[C], T[C]);
        }
        Out.Samples = S + 1;
    }
    while (Leaves.Num() < FMath::Max(1, MaxBoxes) && Axes.Num() > 0)
    {
        int32 Pick = 0;
        for (int32 I = 1; I < Leaves.Num(); ++I)
        {
            Pick = Leaves[I].Width > Leaves[Pick].Width ? I : Pick;
        }
        if (Leaves[Pick].Width <= Tolerance || Deadline.Passed())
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
    Out.StoppedBy = Axes.Num() == 0                       ? TEXT("point")
                    : Out.WorstWidth <= Tolerance         ? TEXT("tolerance")
                    : Out.Boxes >= FMath::Max(1, MaxBoxes) ? TEXT("maxBoxes")
                                                          : TEXT("budgetMs");
    for (int32 C = 0; C < N; ++C)
    {
        Out.Outside += Out.SeenLo[C] < Out.Lo[C] || Out.SeenHi[C] > Out.Hi[C] ? 1 : 0;
    }
    Out.Seconds = Deadline.Spent();
    return Out;
}
} // namespace McpFire
