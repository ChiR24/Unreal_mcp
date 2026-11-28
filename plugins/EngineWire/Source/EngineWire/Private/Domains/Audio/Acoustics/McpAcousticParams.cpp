// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Acoustics/McpAcousticTrace.h"

namespace McpAcousticTrace
{
using McpAcoustic::Bands;
using McpAcoustic::FBands;

TArray<FBands> EnergyTime(const FResponse& Response)
{
    TArray<FBands> Curve = Response.Late;
    const auto Put = [&](double Seconds, const FBands& Energy)
    {
        const int32 Bin = int32(Seconds / Response.BinSeconds);
        if (Bin >= 0 && Bin < Curve.Num())
        {
            for (int32 Band = 0; Band < Bands; ++Band)
            {
                Curve[Bin][Band] += Energy[Band];
            }
        }
    };
    if (Response.bDirectHeard)
    {
        Put(Response.DirectSeconds, Response.DirectEnergy);
    }
    for (const FReflection& Image : Response.Images)
    {
        Put(Image.Seconds, Image.Energy);
    }
    return Curve;
}

TArray<double> Schroeder(const TArray<double>& Energy)
{
    TArray<double> Out;
    Out.SetNumZeroed(Energy.Num());
    double Total = 0.0;
    for (const double Value : Energy)
    {
        Total += Value;
    }
    double Remaining = Total;
    for (int32 Bin = 0; Bin < Energy.Num(); ++Bin)
    {
        Out[Bin] = Remaining > 0.0 && Total > 0.0 ? 10.0 * FMath::LogX(10.0, Remaining / Total) : -400.0;
        Remaining -= Energy[Bin];
    }
    return Out;
}

TOptional<double> DecayTime(const TArray<double>& SchroederDb, double BinSeconds, double FromDb, double ToDb)
{
    // Least squares line through the curve between the two levels (ISO 3382-1, 5.3), its slope read as 60 dB.
    double SumT = 0.0, SumL = 0.0, SumTT = 0.0, SumTL = 0.0;
    int32 Count = 0;
    bool bReached = false;
    for (int32 Bin = 0; Bin < SchroederDb.Num(); ++Bin)
    {
        const double Level = SchroederDb[Bin];
        if (Level > FromDb)
        {
            continue;
        }
        if (Level < ToDb)
        {
            bReached = true;
            break;
        }
        const double T = Bin * BinSeconds;
        SumT += T;
        SumL += Level;
        SumTT += T * T;
        SumTL += T * Level;
        ++Count;
    }
    if (!bReached || Count < 3)
    {
        return TOptional<double>();
    }
    const double Slope = (Count * SumTL - SumT * SumL) / (Count * SumTT - SumT * SumT);
    return Slope < 0.0 ? TOptional<double>(-60.0 / Slope) : TOptional<double>();
}

FParameters Parameters(const TArray<FBands>& Curve, double BinSeconds, double DirectSeconds)
{
    FParameters Out;
    for (int32 Band = 0; Band < Bands; ++Band)
    {
        TArray<double> Energy;
        Energy.SetNumUninitialized(Curve.Num());
        double Total = 0.0, Early50 = 0.0, Early80 = 0.0, Moment = 0.0;
        for (int32 Bin = 0; Bin < Curve.Num(); ++Bin)
        {
            const double Value = Curve[Bin][Band];
            Energy[Bin] = Value;
            const double Since = (Bin + 0.5) * BinSeconds - DirectSeconds;
            Total += Value;
            Early50 += Since <= 0.050 ? Value : 0.0;
            Early80 += Since <= 0.080 ? Value : 0.0;
            Moment += FMath::Max(Since, 0.0) * Value;
        }
        if (Total <= 0.0)
        {
            continue;
        }
        const TArray<double> Db = Schroeder(Energy);
        Out.Edt[Band] = DecayTime(Db, BinSeconds, 0.0, -10.0).Get(0.0);
        Out.T20[Band] = DecayTime(Db, BinSeconds, -5.0, -25.0).Get(0.0);
        const TOptional<double> T30 = DecayTime(Db, BinSeconds, -5.0, -35.0);
        Out.T30[Band] = T30.Get(Out.T20[Band]);
        Out.bT30[Band] = T30.IsSet();
        Out.C50[Band] = Total > Early50 ? 10.0 * FMath::LogX(10.0, Early50 / (Total - Early50)) : 99.0;
        Out.C80[Band] = Total > Early80 ? 10.0 * FMath::LogX(10.0, Early80 / (Total - Early80)) : 99.0;
        Out.D50[Band] = Early50 / Total;
        Out.Ts[Band] = Moment / Total;
    }
    return Out;
}
} // namespace McpAcousticTrace
