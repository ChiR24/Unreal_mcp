// Copyright (c) 2025 EngineWire Contributors
//
// MIL-F-8785C Level 1 limits (Military Specification, Flying Qualities of Piloted Airplanes, 1980: 3.2.2.1.2 short
// period damping, 3.2.1.2 phugoid, 3.3.1.1 Dutch roll for Classes I and IV, 3.3.1.2 roll mode time constant, 3.3.1.3
// spiral), and the tuning that moves the damping and weathercock derivatives until every mode meets them (McpFlightProof.h).

#include "Flight/McpFlightProof.h"

#include "Foundation/Solvers/Validated/McpDualTune.h"

namespace McpFlight
{
namespace
{
struct FResidual
{
    double Value = 0.0;
    double Grad[NumTuned] = {};
};

/** Past Edge on the wrong side, in units of Scale; Below: the mode value must stay below Edge. */
void Hinge(TArray<FResidual>& Out, double Value, const double* Grad, double Edge, bool bBelow, double Scale)
{
    const double Miss = bBelow ? Value - Edge : Edge - Value;
    FResidual R;
    if (Miss > 0.0)
    {
        R.Value = Miss / Scale;
        for (int32 K = 0; K < NumTuned; ++K)
        {
            R.Grad[K] = (bBelow ? Grad[K] : -Grad[K]) / Scale;
        }
    }
    Out.Add(R);
}

TArray<FResidual> Misses(const FModes& Modes, const FLimits& L)
{
    TArray<FResidual> Out;
    if (const FMode* Sp = Modes.Find(TEXT("short_period")))
    {
        Hinge(Out, Sp->Damping, Sp->Gradient, L.ShortPeriodMin + 0.1, false, 0.05);
        Hinge(Out, Sp->Damping, Sp->Gradient, L.ShortPeriodMax - 0.1, true, 0.05);
    }
    if (const FMode* Ph = Modes.Find(TEXT("phugoid")))
    {
        Hinge(Out, Ph->Damping, Ph->Gradient, L.PhugoidMin + 0.02, false, 0.01);
    }
    if (const FMode* Dr = Modes.Find(TEXT("dutch_roll")))
    {
        Hinge(Out, Dr->Damping, Dr->Gradient, L.DutchRollMin + 0.05, false, 0.02);
        double SigmaGrad[NumTuned];
        for (int32 K = 0; K < NumTuned; ++K)
        {
            SigmaGrad[K] = Dr->Gradient[K] * Dr->Frequency + Dr->Damping * Dr->FreqGradient[K];
        }
        Hinge(Out, Dr->Damping * Dr->Frequency, SigmaGrad, L.DutchRollZetaOmega + 0.05, false, 0.02);
        Hinge(Out, Dr->Frequency, Dr->FreqGradient, L.DutchRollOmega + 0.1, false, 0.05);
    }
    if (const FMode* Roll = Modes.Find(TEXT("roll")))
    {
        Hinge(Out, Roll->Re, Roll->Gradient, -1.0 / FMath::Max(0.1, L.RollTauMax - 0.2), true, 0.2);
    }
    if (const FMode* Spiral = Modes.Find(TEXT("spiral")))
    {
        Hinge(Out, Spiral->Re, Spiral->Gradient, FMath::Loge(2.0) / (1.2 * L.SpiralDoubleMin), true, 0.002);
    }
    return Out;
}
} // namespace

FLimits LimitsFor(TCHAR Category)
{
    FLimits L;
    if (Category == TEXT('B') || Category == TEXT('b'))
    {
        L.ShortPeriodMin = 0.30, L.ShortPeriodMax = 2.00;
        L.DutchRollMin = 0.08, L.DutchRollZetaOmega = 0.15, L.DutchRollOmega = 0.4;
        L.RollTauMax = 1.4, L.SpiralDoubleMin = 20.0;
    }
    else if (Category == TEXT('C') || Category == TEXT('c'))
    {
        L.DutchRollMin = 0.08, L.DutchRollZetaOmega = 0.15, L.DutchRollOmega = 1.0;
    }
    return L;
}

FTuning TuneModes(FAircraft& Aircraft, double Speed, const FLimits& Limits, const TArray<int32>& Which)
{
    FTuning Out;
    const FAircraft Start = Aircraft;
    static const double Lo[NumTuned] = {-60.0, -1.5, -1.0, 0.01, -0.3};
    static const double Hi[NumTuned] = {-1.0, -0.05, -0.01, 0.4, -0.005};
    TArray<McpValidated::FTuneParam> Params;
    for (const int32 K : Which)
    {
        const double Now = TunedRef(Aircraft, K);
        Params.Add({TunedName(K), FMath::Clamp(Now, Lo[K], Hi[K]), FMath::Min(Lo[K], Now), FMath::Max(Hi[K], Now)});
    }
    const TTuned<double> Given = TunedOf(Start);
    auto Model = [&](const TArray<FDual>& P, TArray<FDual>& R) {
        FAircraft Trial = Start;
        for (int32 I = 0; I < Which.Num(); ++I)
        {
            TunedRef(Trial, Which[I]) = P[I].V;
        }
        const FModes Modes = ModesAt(Trial, Trim(Trial, Speed));
        R.Reset();
        for (const FResidual& Miss : Misses(Modes, Limits))
        {
            FDual Each(Miss.Value);
            for (int32 I = 0; I < Which.Num(); ++I)
            {
                Each.D[I] = Miss.Grad[Which[I]];
            }
            R.Add(Each);
        }
        // a light pull back toward the derivatives as given, so a met limit does not drift them
        for (int32 I = 0; I < Which.Num(); ++I)
        {
            const double Range = Hi[Which[I]] - Lo[Which[I]];
            R.Add((P[I] - Given.Values[Which[I]]) * (0.02 / Range));
        }
    };
    const McpValidated::FTuneResult Fit = McpValidated::Tune(Params, Model, 80, 1e-12);
    Out.Iterations = Fit.Iterations;
    for (int32 I = 0; I < Which.Num(); ++I)
    {
        double& Slot = TunedRef(Aircraft, Which[I]);
        if (FMath::Abs(Fit.Values[I] - Slot) > 1e-9 * FMath::Max(1.0, FMath::Abs(Slot)))
        {
            Out.Changed.Add(FString::Printf(TEXT("%s %.4g -> %.4g"), TunedName(Which[I]), Slot, Fit.Values[I]));
        }
        Slot = Fit.Values[I];
    }
    const FModes Modes = ModesAt(Aircraft, Trim(Aircraft, Speed));
    Out.bMet = Modes.bFound && Judge(Modes, Limits).Failed.IsEmpty();
    return Out;
}
} // namespace McpFlight
