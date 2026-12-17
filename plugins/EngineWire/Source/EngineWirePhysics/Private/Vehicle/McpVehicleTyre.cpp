// Copyright (c) 2025 EngineWire Contributors
//
// Chaos's lateral slip graph and the Magic Formula fit (McpVehicleTyre.h).

#include "Vehicle/McpVehicleTyre.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

#include "Foundation/Solvers/Validated/McpDualTune.h"

namespace McpVehicle
{
using McpValidated::FInterval;
using McpValidated::FTaylorModel;

namespace
{
/** max(0, D) over the box, keeping D's dependence: the chord over the hinge where D's bounds hold 0. */
FTaylorModel Hinge(const FTaylorModel& D)
{
    const FInterval Gap = D.Bound();
    if (Gap.Hi <= 0.0)
    {
        return D * 0.0;
    }
    if (Gap.Lo >= 0.0)
    {
        return D;
    }
    const double Lambda = Gap.Hi / (Gap.Hi - Gap.Lo), Mu = -Gap.Lo * Gap.Hi / (Gap.Hi - Gap.Lo);
    return McpValidated::AddInterval(D * Lambda, FInterval(0.0, McpValidated::Up(Mu)));
}

} // namespace

FTaylorModel GraphModel(const FGraph& G, const FTaylorModel& Deg, bool bOdd)
{
    const double Step = G.Step();
    const double Slope0 = (G.Y[1] - G.Y[0]) / Step;
    FTaylorModel Out = (Deg - G.X[0]) * Slope0;
    for (int32 K = 1; K < G.Y.Num(); ++K)
    {
        const double Before = (G.Y[K] - G.Y[K - 1]) / Step, After = K + 1 < G.Y.Num() ? (G.Y[K + 1] - G.Y[K]) / Step : 0.0;
        const double Knot = G.X[0] + K * Step;
        if (After != Before)
        {
            Out += (bOdd ? Hinge(Deg - Knot) - Hinge(-Deg - Knot) : Hinge(Deg - Knot)) * (After - Before);
        }
    }
    // the graph's value at no slip: a step through vy = 0 for the mirrored graph
    const double Y0 = FMath::Abs(G.Y[0]) + G.Slack();
    return bOdd ? McpValidated::AddInterval(Out, FInterval(-Y0, Y0)) : McpValidated::AddInterval(Out + G.Y[0], FInterval(-G.Slack(), G.Slack()));
}

double FGraph::MaxSlopeRad() const
{
    double Most = 0.0;
    for (int32 K = 0; K + 1 < Y.Num(); ++K)
    {
        Most = FMath::Max(Most, (Y[K + 1] - Y[K]) / Step());
    }
    return Most * (180.0 / UE_DOUBLE_PI);
}

double FGraph::Slack() const
{
    // EvaluateY picks the segment by the uniform step from X[0] but ramps from the sample's own X: where the float
    // steps drift from the uniform knots the line it follows moves by the segment's slope times the drift
    double Most = 0.0;
    const double S = Step();
    for (int32 K = 0; K + 1 < Y.Num(); ++K)
    {
        const double Drift = FMath::Max(FMath::Abs(X[K] - (X[0] + K * S)), FMath::Abs(X[K + 1] - (X[0] + (K + 1) * S)));
        Most = FMath::Max(Most, FMath::Abs(Y[K + 1] - Y[K]) / S * Drift * 2.0);
    }
    return Most;
}

TArray<double> ChaosSamplePoints(double MaxTime)
{
    // FChaosVehicleWheel::FillWheelSetup: for (float X = 0; X <= MaxTime; X += (MaxTime / NumSamples)), NumSamples 20
    TArray<double> Out;
    const float Max = static_cast<float>(MaxTime);
    const float NumSamples = 20.0f;
    if (Max > 0.0f)
    {
        for (float X = 0.0f; X <= Max; X += (Max / NumSamples))
        {
            Out.Add(X);
        }
    }
    return Out;
}

double GraphSpanDeg(double MinDeg)
{
    return FMath::CeilToDouble(FMath::Max(MinDeg, 0.0) * 64.0 / 20.0) * 20.0 / 64.0;
}

FTyreFit FitMagicFormula(const TArray<FVector2D>& Samples, const FPacejka& Start)
{
    using McpValidated::FDual;
    FTyreFit Out;
    if (Samples.Num() < 4)
    {
        Out.Why = TEXT("a Magic Formula fit needs at least four (slip angle, Fy / Fz) samples");
        return Out;
    }
    // residuals in hundredths of Fy / Fz; E stays at or below 1, where the formula keeps one peak
    const McpValidated::FTuneResult Fit = McpValidated::Tune(
        {{TEXT("B"), Start.B, 0.1, 200.0}, {TEXT("C"), Start.C, 0.3, 3.0}, {TEXT("D"), Start.D, 0.01, 5.0}, {TEXT("E"), Start.E, -20.0, 1.0}},
        [&](const TArray<FDual>& P, TArray<FDual>& R) {
            R.Reset();
            for (const FVector2D& Each : Samples)
            {
                const FDual Alpha(FMath::DegreesToRadians(FMath::Abs(Each.X)));
                const double Sign = Each.X < 0.0 ? -1.0 : 1.0;
                R.Add((MagicFormulaOf(P[0], P[1], P[2], P[3], Alpha) * Sign - Each.Y) * 100.0);
            }
        },
        200, 1e-12);
    Out.Iterations = Fit.Iterations;
    double Sum = 0.0;
    for (const double Each : Fit.Residuals)
    {
        Sum += FMath::Square(Each * 0.01);
    }
    Out.Rms = FMath::Sqrt(Sum / Samples.Num());
    Out.Tyre.B = Fit.Values[0], Out.Tyre.C = Fit.Values[1], Out.Tyre.D = Fit.Values[2], Out.Tyre.E = Fit.Values[3];
    Out.bOk = Fit.bConverged;
    if (!Out.bOk)
    {
        Out.Why = FString::Printf(TEXT("the Magic Formula fit did not converge in %d iterations (rms %.4g)"), Fit.Iterations, Out.Rms);
    }
    return Out;
}
} // namespace McpVehicle
