// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Acoustics/McpAcousticBands.h"

namespace McpAcoustic
{
namespace
{
FSurface MakeSurface(const TCHAR* Name, std::initializer_list<double> Absorption, double Scattering, double Density)
{
    FSurface Out;
    Out.Name = Name;
    int32 Band = 0;
    for (const double Value : Absorption)
    {
        Out.Absorption[Band++] = Value;
    }
    Out.Scattering = Scattering;
    Out.DensityKgM3 = Density;
    return Out;
}

// Typical tabulated absorption per octave (125 Hz-4 kHz) for common building and ground surfaces.
TArray<FSurface> BuildSurfaces()
{
    return {
        MakeSurface(TEXT("concrete"), {0.01, 0.01, 0.02, 0.02, 0.02, 0.05}, 0.05, 2400.0),
        MakeSurface(TEXT("brick"), {0.03, 0.03, 0.03, 0.04, 0.05, 0.07}, 0.10, 1800.0),
        MakeSurface(TEXT("plaster"), {0.013, 0.015, 0.02, 0.03, 0.04, 0.05}, 0.05, 1200.0),
        MakeSurface(TEXT("gypsum"), {0.29, 0.10, 0.05, 0.04, 0.07, 0.09}, 0.05, 800.0),
        MakeSurface(TEXT("wood"), {0.15, 0.11, 0.10, 0.07, 0.06, 0.07}, 0.10, 600.0),
        MakeSurface(TEXT("glass"), {0.35, 0.25, 0.18, 0.12, 0.07, 0.04}, 0.02, 2500.0),
        MakeSurface(TEXT("carpet"), {0.02, 0.06, 0.14, 0.37, 0.60, 0.65}, 0.10, 300.0),
        MakeSurface(TEXT("curtain"), {0.14, 0.35, 0.55, 0.72, 0.70, 0.65}, 0.30, 400.0),
        MakeSurface(TEXT("tile"), {0.01, 0.01, 0.01, 0.01, 0.02, 0.02}, 0.02, 2600.0),
        MakeSurface(TEXT("grass"), {0.11, 0.26, 0.60, 0.69, 0.92, 0.99}, 0.50, 1000.0),
        MakeSurface(TEXT("water"), {0.008, 0.008, 0.013, 0.015, 0.02, 0.025}, 0.02, 1000.0),
        MakeSurface(TEXT("metal"), {0.05, 0.10, 0.10, 0.10, 0.07, 0.02}, 0.05, 7800.0),
        MakeSurface(TEXT("acoustic"), {0.70, 0.66, 0.72, 0.92, 0.88, 0.75}, 0.10, 200.0),
        MakeSurface(TEXT("earth"), {0.15, 0.25, 0.40, 0.55, 0.60, 0.60}, 0.40, 1500.0),
        MakeSurface(TEXT("rock"), {0.02, 0.02, 0.03, 0.04, 0.05, 0.07}, 0.40, 2600.0),
        MakeSurface(TEXT("snow"), {0.45, 0.75, 0.90, 0.95, 0.95, 0.95}, 0.30, 300.0),
        MakeSurface(TEXT("foliage"), {0.03, 0.06, 0.11, 0.17, 0.27, 0.31}, 0.70, 100.0),
        MakeSurface(TEXT("seating"), {0.60, 0.74, 0.88, 0.96, 0.93, 0.85}, 0.70, 300.0),
    };
}

// The words a material's name may carry for each surface, first match wins (so "acoustic tile" reads as acoustic).
const TArray<TPair<FString, FString>>& SurfaceWords()
{
    static const TArray<TPair<FString, FString>> Words = {
        {TEXT("acoustic"), TEXT("acoustic")}, {TEXT("foam"), TEXT("acoustic")}, {TEXT("panel_abs"), TEXT("acoustic")},
        {TEXT("carpet"), TEXT("carpet")}, {TEXT("rug"), TEXT("carpet")}, {TEXT("curtain"), TEXT("curtain")},
        {TEXT("fabric"), TEXT("curtain")}, {TEXT("cloth"), TEXT("curtain")}, {TEXT("velvet"), TEXT("curtain")},
        {TEXT("seat"), TEXT("seating")}, {TEXT("sofa"), TEXT("seating")}, {TEXT("cushion"), TEXT("seating")},
        {TEXT("glass"), TEXT("glass")}, {TEXT("window"), TEXT("glass")}, {TEXT("tile"), TEXT("tile")},
        {TEXT("marble"), TEXT("tile")}, {TEXT("ceramic"), TEXT("tile")}, {TEXT("porcelain"), TEXT("tile")},
        {TEXT("concrete"), TEXT("concrete")}, {TEXT("cement"), TEXT("concrete")}, {TEXT("brick"), TEXT("brick")},
        {TEXT("gypsum"), TEXT("gypsum")}, {TEXT("drywall"), TEXT("gypsum")}, {TEXT("plaster"), TEXT("plaster")},
        {TEXT("wood"), TEXT("wood")}, {TEXT("timber"), TEXT("wood")}, {TEXT("plank"), TEXT("wood")},
        {TEXT("metal"), TEXT("metal")}, {TEXT("steel"), TEXT("metal")}, {TEXT("iron"), TEXT("metal")},
        {TEXT("alumin"), TEXT("metal")}, {TEXT("grass"), TEXT("grass")}, {TEXT("lawn"), TEXT("grass")},
        {TEXT("water"), TEXT("water")}, {TEXT("ocean"), TEXT("water")}, {TEXT("snow"), TEXT("snow")},
        {TEXT("leaf"), TEXT("foliage")}, {TEXT("foliage"), TEXT("foliage")}, {TEXT("bush"), TEXT("foliage")},
        {TEXT("dirt"), TEXT("earth")}, {TEXT("soil"), TEXT("earth")}, {TEXT("mud"), TEXT("earth")},
        {TEXT("earth"), TEXT("earth")}, {TEXT("sand"), TEXT("earth")}, {TEXT("rock"), TEXT("rock")},
        {TEXT("stone"), TEXT("rock")}, {TEXT("cliff"), TEXT("rock")}, {TEXT("cave"), TEXT("rock")},
    };
    return Words;
}

struct FCx
{
    double R = 0.0, I = 0.0;
};
FCx Add(FCx A, FCx B) { return {A.R + B.R, A.I + B.I}; }
FCx Sub(FCx A, FCx B) { return {A.R - B.R, A.I - B.I}; }
FCx Mul(FCx A, FCx B) { return {A.R * B.R - A.I * B.I, A.R * B.I + A.I * B.R}; }
FCx Div(FCx A, FCx B)
{
    const double D = B.R * B.R + B.I * B.I;
    return {(A.R * B.R + A.I * B.I) / D, (A.I * B.R - A.R * B.I) / D};
}
FCx Sqrt(FCx A)
{
    const double M = FMath::Sqrt(FMath::Sqrt(A.R * A.R + A.I * A.I));
    const double Angle = 0.5 * FMath::Atan2(A.I, A.R);
    return {M * FMath::Cos(Angle), M * FMath::Sin(Angle)};
}
double Abs(FCx A) { return FMath::Sqrt(A.R * A.R + A.I * A.I); }

struct FBiquad
{
    double B0 = 1.0, B2 = -1.0, A1 = 0.0, A2 = 0.0; // b1 = 0: zeros at z = 1 and z = -1
};
} // namespace

const TArray<FSurface>& Surfaces()
{
    static const TArray<FSurface> All = BuildSurfaces();
    return All;
}

const FSurface* FindSurface(const FString& Name)
{
    return Surfaces().FindByPredicate([&Name](const FSurface& Surface) { return Surface.Name.Equals(Name, ESearchCase::IgnoreCase); });
}

const FSurface& SurfaceForName(const FString& MaterialName)
{
    const FString Lower = MaterialName.ToLower();
    for (const TPair<FString, FString>& Word : SurfaceWords())
    {
        if (Lower.Contains(Word.Key))
        {
            return *FindSurface(Word.Value);
        }
    }
    return *FindSurface(TEXT("plaster"));
}

double AirAttenuationDbPerM(double Hz, double TemperatureC, double HumidityPct, double PressureKPa)
{
    const double T = TemperatureC + 273.15, T0 = 293.15, T01 = 273.16, Pa = PressureKPa / 101.325;
    const double C = -6.8346 * FMath::Pow(T01 / T, 1.261) + 4.6151;
    const double H = HumidityPct * FMath::Pow(10.0, C) / Pa; // molar concentration of water vapour, %
    const double FrO = Pa * (24.0 + 4.04e4 * H * (0.02 + H) / (0.391 + H));
    const double FrN = Pa * FMath::Pow(T / T0, -0.5) * (9.0 + 280.0 * H * FMath::Exp(-4.170 * (FMath::Pow(T / T0, -1.0 / 3.0) - 1.0)));
    const double F2 = Hz * Hz;
    return 8.686 * F2 *
           (1.84e-11 / Pa * FMath::Sqrt(T / T0) +
            FMath::Pow(T / T0, -2.5) * (0.01275 * FMath::Exp(-2239.1 / T) / (FrO + F2 / FrO) + 0.1068 * FMath::Exp(-3352.0 / T) / (FrN + F2 / FrN)));
}

FBands AirEnergyPerCm(double TemperatureC, double HumidityPct)
{
    FBands Out;
    for (int32 Band = 0; Band < Bands; ++Band)
    {
        Out[Band] = FMath::Pow(10.0, -AirAttenuationDbPerM(BandHz[Band], TemperatureC, HumidityPct) / 1000.0);
    }
    return Out;
}

void OctaveFilter(TArray<float>& Samples, double Centre, double SampleRate)
{
    const double Fs2 = 2.0 * SampleRate;
    const double Low = Fs2 * FMath::Tan(PI * Centre / FMath::Sqrt(2.0) / SampleRate);
    const double High = Fs2 * FMath::Tan(PI * FMath::Min(Centre * FMath::Sqrt(2.0), 0.45 * SampleRate) / SampleRate);
    const double W0Sq = Low * High, Width = High - Low;
    TArray<FBiquad> Sections;
    for (int32 K = 0; K < 3; ++K) // third-order low-pass prototype poles, each giving two band-pass poles
    {
        const double Angle = PI * (2.0 * K + 4.0) / 6.0;
        const FCx P = {FMath::Cos(Angle), FMath::Sin(Angle)};
        const FCx PB = {P.R * Width, P.I * Width};
        const FCx Root = Sqrt(Sub(Mul(PB, PB), {4.0 * W0Sq, 0.0}));
        for (const FCx& S : {FCx{0.5 * (PB.R + Root.R), 0.5 * (PB.I + Root.I)}, FCx{0.5 * (PB.R - Root.R), 0.5 * (PB.I - Root.I)}})
        {
            const FCx Z = Div(Add({Fs2, 0.0}, S), Sub({Fs2, 0.0}, S));
            if (Z.I > 1e-12)
            {
                FBiquad Section;
                Section.A1 = -2.0 * Z.R;
                Section.A2 = Z.R * Z.R + Z.I * Z.I;
                Sections.Add(Section);
            }
        }
    }
    // Unit gain at the centre the analogue band maps to.
    const double Omega = 2.0 * FMath::Atan(FMath::Sqrt(W0Sq) / Fs2);
    const FCx Zinv = {FMath::Cos(Omega), -FMath::Sin(Omega)}, Zinv2 = Mul(Zinv, Zinv);
    double Gain = 1.0;
    for (const FBiquad& Section : Sections)
    {
        const FCx Num = Sub({1.0, 0.0}, Zinv2);
        const FCx Den = Add(Add({1.0, 0.0}, {Section.A1 * Zinv.R, Section.A1 * Zinv.I}), {Section.A2 * Zinv2.R, Section.A2 * Zinv2.I});
        Gain *= Abs(Num) / Abs(Den);
    }
    if (Sections.Num() > 0 && Gain > 0.0)
    {
        Sections[0].B0 /= Gain;
        Sections[0].B2 /= Gain;
    }
    for (const FBiquad& Section : Sections)
    {
        double X1 = 0.0, X2 = 0.0, Y1 = 0.0, Y2 = 0.0;
        for (float& Sample : Samples)
        {
            const double X = Sample;
            const double Y = Section.B0 * X + Section.B2 * X2 - Section.A1 * Y1 - Section.A2 * Y2;
            X2 = X1;
            X1 = X;
            Y2 = Y1;
            Y1 = Y;
            Sample = static_cast<float>(Y);
        }
    }
}
} // namespace McpAcoustic
