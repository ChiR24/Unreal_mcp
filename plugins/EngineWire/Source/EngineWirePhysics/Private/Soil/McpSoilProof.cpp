// Copyright (c) 2025 EngineWire Contributors
//
// Each body's sinkage over the soil box (McpSoil.h). The force only grows with sinkage, so the sinkage of every soil
// in the box lies between the root of the box's upper force bound (the interval law, the wheel by its left sum) and
// the root of its lower bound (the wheel by its right sum); bisection brackets both, outward. The game's midpoint
// rule lies between the two sums, so the sinkage it settles at lies inside too. Sampled soils (the box's corners and
// seeded points) are solved as points and must fall inside; the settling damping and the stiffest settle rate come from
// the law's slope at the roots. The game draws one soil from the box each Play and damps it as it does the box's
// centre, so a soft soil creeps to rest: the box's centre and corners are run as the game runs them (a force per frame
// of FrameSeconds) and the slowest of them to settle sets the kept Play test's hold.

#include "Soil/McpSoilModel.h"

#include "Math/RandomStream.h"

namespace McpSoil
{
namespace
{
struct FNamedSoil
{
    const TCHAR* Name;
    double N, Kc, Kphi;
};
// Wong (2008), Theory of Ground Vehicles, 4th ed., Table 2.3 (after Bekker and the Land Locomotion Laboratory)
const FNamedSoil Soils[] = {
    {TEXT("dry_sand"), 1.1, 0.99, 1528.43},    {TEXT("sandy_loam"), 0.7, 5.27, 1515.04}, {TEXT("sandy_loam_michigan"), 0.9, 52.53, 1127.97},
    {TEXT("clayey_soil"), 0.5, 13.19, 692.15}, {TEXT("heavy_clay"), 0.13, 12.70, 1555.95}, {TEXT("lean_clay"), 0.2, 16.43, 1724.69},
    {TEXT("snow_us"), 1.6, 4.37, 196.72},      {TEXT("snow_sweden"), 1.44, 10.55, 66.08},
};

/** The least sinkage at which Force (increasing) reaches W, bracketed in [0, Most]: (below, at or above). */
void Bracket(TFunctionRef<double(double)> Force, double W, double Most, double& Below, double& Above)
{
    Below = 0.0, Above = Most;
    for (int32 K = 0; K < 80 && Above - Below > 1e-9 * FMath::Max(1.0, Above); ++K)
    {
        const double Mid = 0.5 * (Below + Above);
        (Force(Mid) >= W ? Above : Below) = Mid;
    }
}

double MostOf(const FSpec& Spec, const FBody& B) { return B.Shape == EShape::Wheel ? FMath::Min(B.RadiusCm, Spec.DepthCm) : Spec.DepthCm; }

/** The director's tick for one soil, from rest Drop over the soil: the soil's force (a wheel's depth held under its
 *  axle) less the damping, pushed up once per frame. The last time the sinkage lay more than SettleCm from Rest, or -1
 *  when it is still out at SettleHorizon; at rest (a micron and a hundredth of a mm a second off) it stays. */
double SettleOf(const FSpec& Spec, const FBody& B, double Drop, double Damping, double Kc, double Kphi, double N, double Rest)
{
    double Z = -Drop, V = 0.0, Last = 0.0;
    for (int32 F = 1; F * FrameSeconds <= SettleHorizon(); ++F)
    {
        const double Depth = B.Shape == EShape::Wheel ? FMath::Min(Z, 0.999 * B.RadiusCm) : Z;
        const double Up = Z > 0.0 ? FMath::Max(0.0, ForceAt(B, Depth, Kc, Kphi, N) + Damping * V) : 0.0;
        V += (Spec.Gravity - Up / B.MassKg) * FrameSeconds;
        Z += V * FrameSeconds;
        Last = FMath::Abs(Z - Rest) > SettleCm ? F * FrameSeconds : Last;
        if (FMath::Abs(Z - Rest) < 1e-4 && FMath::Abs(V) < 1e-3)
        {
            return Last;
        }
    }
    return FMath::Abs(Z - Rest) > SettleCm ? -1.0 : Last;
}
} // namespace

const TArray<FString>& SoilNames()
{
    static const TArray<FString> Names = [] {
        TArray<FString> Out;
        for (const FNamedSoil& S : Soils) Out.Add(S.Name);
        return Out;
    }();
    return Names;
}

bool NamedSoil(const FString& Name, FSoil& Out)
{
    for (const FNamedSoil& S : Soils)
    {
        if (Name.Equals(S.Name, ESearchCase::IgnoreCase))
        {
            Out.Name = S.Name, Out.Kc = FInterval(S.Kc), Out.Kphi = FInterval(S.Kphi), Out.N = FInterval(S.N);
            return true;
        }
    }
    return false;
}

double ForceAt(const FBody& B, double Z, double Kc, double Kphi, double N) { return Z > 0.0 ? BodyForce<double>(B, Z, Kc, Kphi, N) : 0.0; }

FSinkage Prove(const FSpec& Spec, const FBody& B)
{
    FSinkage Out;
    const FSoil& S = Spec.Soil;
    const double W = B.MassKg * Spec.Gravity, Most = MostOf(Spec, B);
    auto Upper = [&](double Z) { return BodyForce<FInterval>(B, FInterval(Z), S.Kc, S.Kphi, S.N, 0.0).Hi; };
    auto Lower = [&](double Z) { return BodyForce<FInterval>(B, FInterval(Z), S.Kc, S.Kphi, S.N, 1.0).Lo; };
    if (Lower(Most) < W)
    {
        Out.bBounded = false;
        Out.Why = B.Shape == EShape::Wheel && Most >= B.RadiusCm ? TEXT("some soil in the range lets it sink past its axle") : TEXT("some soil in the range lets it sink through the soil's depth");
    }
    double Below = 0.0, Above = 0.0, Unused = 0.0;
    Bracket(Upper, W, Most, Below, Unused);
    Bracket(Lower, W, Most, Unused, Above);
    Out.Z = FInterval(Below, Above);
    // the deepest on the way down: from rest at its start height, damping only takes energy, so the soil's work up to
    // the deepest point (above the lower bound's left sum) cannot pass the weight's
    // (steps of a 4000th of the likely span, at most 20000 of them; none reached: the soil's depth)
    const double Drop = FMath::Max(0.0, B.Start.Z - B.LowCm - B.SurfaceZ);
    const double Dz = FMath::Max(FMath::Min(Most, 3.0 * Above + 3.0 * Drop) / 4000.0, 1e-6);
    double Work = 0.0;
    Out.DeepestCm = Most;
    for (int32 K = 0; K < 20000 && (K + 1) * Dz <= Most; ++K)
    {
        Work += FMath::Max(0.0, Lower(K * Dz)) * Dz;
        if (Work >= W * (Drop + (K + 1) * Dz))
        {
            Out.DeepestCm = FMath::Max(Above, (K + 1) * Dz);
            break;
        }
    }
    // the box's centre, its corners and seeded soils, solved as points by the game's own rule
    auto Root = [&](double Kc, double Kphi, double N) {
        double Lo = 0.0, Hi = 0.0;
        Bracket([&](double Z) { return ForceAt(B, Z, Kc, Kphi, N); }, W, Most, Lo, Hi);
        return 0.5 * (Lo + Hi);
    };
    auto Slope = [&](double Z, double Kc, double Kphi, double N) {
        const double H = FMath::Max(1e-4, 1e-3 * Z);
        return (ForceAt(B, Z + H, Kc, Kphi, N) - ForceAt(B, FMath::Max(1e-9, Z - H), Kc, Kphi, N)) / (Z + H - FMath::Max(1e-9, Z - H));
    };
    const double Kc0 = S.Kc.Mid(), Kphi0 = S.Kphi.Mid(), N0 = S.N.Mid();
    Out.Nominal = Root(Kc0, Kphi0, N0);
    Out.Damping = 2.0 * Zeta * FMath::Sqrt(FMath::Max(0.0, Slope(Out.Nominal, Kc0, Kphi0, N0)) * B.MassKg);
    Out.SeenLo = Out.SeenHi = Out.Nominal;
    // settling: the centre and the corners (the slowest lies at a corner, the box's softest or most damped soil)
    Out.SettleSeconds = Out.bBounded ? SettleOf(Spec, B, Drop, Out.Damping, Kc0, Kphi0, N0, Out.Nominal) : -1.0;
    FRandomStream Random(1234);
    double Stiffest = 0.0;
    for (int32 K = 0; K < 8 + Spec.Samples; ++K)
    {
        auto Pick = [&](const FInterval& R, int32 Bit) { return K < 8 ? ((K >> Bit) & 1 ? R.Hi : R.Lo) : FMath::Lerp(R.Lo, R.Hi, Random.FRand()); };
        const double Kc = Pick(S.Kc, 0), Kphi = Pick(S.Kphi, 1), N = Pick(S.N, 2);
        const double Z = Root(Kc, Kphi, N);
        Out.SeenLo = FMath::Min(Out.SeenLo, Z), Out.SeenHi = FMath::Max(Out.SeenHi, Z);
        Out.Outside += Out.bBounded && (Z < Out.Z.Lo - 1e-6 || Z > Out.Z.Hi + 1e-6) ? 1 : 0;
        Stiffest = FMath::Max(Stiffest, Slope(Z, Kc, Kphi, N));
        if (K < 8 && Out.SettleSeconds >= 0.0)
        {
            const double Corner = SettleOf(Spec, B, Drop, Out.Damping, Kc, Kphi, N, Z);
            Out.SettleSeconds = Corner < 0.0 ? -1.0 : FMath::Max(Out.SettleSeconds, Corner);
        }
    }
    Out.Omega = FMath::Sqrt(Stiffest / FMath::Max(1e-6, B.MassKg));
    if (B.Shape == EShape::Plate)
    {
        Out.PressureKPa = W * 1e-5 / (4.0 * B.Half.X * B.Half.Y * 1e-4);
    }
    else
    {
        // contact chord at the nominal sinkage, and Bekker's rolling-wheel closed form (small sinkage, front arc only;
        // its 3 - n divides, so it has no value from n = 3 on)
        const double Chord = 2.0 * FMath::Sqrt(FMath::Max(0.0, Out.Nominal * (2.0 * B.RadiusCm - Out.Nominal)));
        Out.PressureKPa = Chord > 0.0 ? W * 1e-5 / (B.WidthCm * Chord * 1e-4) : 0.0;
        const double D = 2.0 * B.RadiusCm / 100.0, Bm = B.WidthCm / 100.0;
        const double Rolling = N0 < 3.0 ? 100.0 * FMath::Pow(3.0 * W * 1e-5 / ((3.0 - N0) * (Kc0 + Bm * Kphi0) * FMath::Sqrt(D)), 2.0 / (2.0 * N0 + 1.0)) : -1.0;
        Out.BekkerRollingCm = FMath::IsFinite(Rolling) && Rolling >= 0.0 ? Rolling : -1.0;
    }
    return Out;
}
} // namespace McpSoil
