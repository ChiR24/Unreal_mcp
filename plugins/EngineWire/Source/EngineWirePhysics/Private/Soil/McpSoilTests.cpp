// Copyright (c) 2025 EngineWire Contributors
//
// Known answers for the soil law and its proof.
//   Plate: for one soil the sinkage of a plate carrying W is the closed form z = (W / ((kc / b + kphi) A))^(1/n), and
//   the proven interval holds it and is narrow.
//   Wheel: the contact integral by an independent 4000-slice quadrature lies between the left and right 16-slice sums,
//   and its root lies inside the proven interval, as does the game's midpoint root.
//   Bekker: a static wheel carries its load on both halves of its arc, so its sinkage is the towed wheel's (front arc
//   only) at half the load; Bekker's closed form for the towed wheel at W / 2 agrees within 10% for every soil and size.
//   Deepest: undamped from rest a plate turns at (n + 1)^(1/n) times its rest sinkage, and the energy bound holds it.
//   Boxes: on random soil boxes every sampled soil's sinkage falls inside the proof (none outside), and so does every
//   random plate's closed form; a load the soil cannot carry is unbounded.
// Rolling (EngineWire.Physics.Soil.Rolling): Bekker's closed form divides by 3 - n, so at n = 3 a wheel's report leaves
//   it out and the reply holds no inf (UE's JSON writer prints %.17g, so an inf would make the reply unreadable).
// Settle (EngineWire.Physics.Soil.Settle): the game's settling, run as the director runs it, against an independent
//   simulation of the same tick (Python, from rest, a 1/30 s frame, the soil's force less the damping): the 400 kg
//   crate on US snow is within 0.05 cm of its rest after 0.70 s; a 3 t pallet on 1 m^2 of Swedish snow known only to
//   60% has a corner soil 7.8 s slow, past the 6 s a fixed hold gave, so its hold is 13 s; at 70% one corner takes
//   44.6 s, past the 39.3 s a 60 s hold can see, and it does not settle in game.
// Grid (EngineWire.Physics.Soil.Grid): the cell count is taken as doubles: a 268 km strip at 25 cm is 4 x 1073741849
//   cells, whose int32 product wraps to 100 and was taken for a small field.

#include "Soil/McpSoilModel.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Math/RandomStream.h"
#include "Misc/AutomationTest.h"

#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpSoilTest, "EngineWire.Physics.Soil.Sinkage", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpSoilRollingTest, "EngineWire.Physics.Soil.Rolling", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpSoilSettleTest, "EngineWire.Physics.Soil.Settle", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpSoilGridTest, "EngineWire.Physics.Soil.Grid", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpSoil::SoilTesting
{

FBody SoilPlate(double MassKg, double XCm, double YCm)
{
    FBody B;
    B.Name = TEXT("Plate"), B.Shape = EShape::Plate, B.MassKg = MassKg, B.Half = FVector2D(0.5 * XCm, 0.5 * YCm);
    return B;
}

FBody SoilWheel(double MassKg, double RCm, double WCm)
{
    FBody B;
    B.Name = TEXT("Wheel"), B.Shape = EShape::Wheel, B.MassKg = MassKg, B.RadiusCm = RCm, B.WidthCm = WCm;
    return B;
}

FSpec SoilBox(double Kc, double Kphi, double N, double Spread, double Depth = 200.0)
{
    FSpec S;
    S.Soil.Name = TEXT("test");
    S.Soil.Kc = FInterval(Kc * (1.0 - Spread), Kc * (1.0 + Spread));
    S.Soil.Kphi = FInterval(Kphi * (1.0 - Spread), Kphi * (1.0 + Spread));
    S.Soil.N = FInterval(N * (1.0 - Spread), N * (1.0 + Spread));
    S.DepthCm = Depth, S.Gravity = 980.0, S.Samples = 64;
    return S;
}

/** The wheel's contact force by plain fine quadrature (midpoints of 4000 slices), written apart from McpSoilModel.h. */
double FineWheel(double RCm, double WCm, double Z, double Kc, double Kphi, double N)
{
    const double R = RCm / 100.0, B = WCm / 100.0, Cos0 = 1.0 - Z / RCm, Theta0 = std::acos(Cos0);
    double Sum = 0.0;
    for (int32 J = 0; J < 4000; ++J)
    {
        const double C = std::cos(Theta0 * (J + 0.5) / 4000.0);
        Sum += std::pow(R * (C - Cos0), N) * C;
    }
    return 2.0 * B * R * (Kc / B + Kphi) * Sum * Theta0 / 4000.0 * 1e5;
}

double SoilRoot(TFunctionRef<double(double)> F, double W, double Hi)
{
    double Lo = 0.0;
    for (int32 K = 0; K < 100; ++K)
    {
        const double Mid = 0.5 * (Lo + Hi);
        (F(Mid) >= W ? Hi : Lo) = Mid;
    }
    return 0.5 * (Lo + Hi);
}

struct FSoilRow
{
    const TCHAR* Name;
    double Kc, Kphi, N;
};
const FSoilRow SoilRows[] = {{TEXT("snow_us"), 4.37, 196.72, 1.6}, {TEXT("dry_sand"), 0.99, 1528.43, 1.1}, {TEXT("sandy_loam"), 5.27, 1515.04, 0.7}, {TEXT("clayey_soil"), 13.19, 692.15, 0.5}};
} // namespace McpSoil::SoilTesting

bool FMcpSoilTest::RunTest(const FString& Parameters)
{
    using McpSoil::EShape, McpSoil::FBody, McpSoil::FInterval, McpSoil::FSinkage, McpSoil::FSoil, McpSoil::FSpec, McpSoil::Prove, McpSoil::WheelForce;
    using namespace McpSoil::SoilTesting;
    // every named soil resolves
    for (const FString& Name : McpSoil::SoilNames())
    {
        FSoil Soil;
        TestTrue(*FString::Printf(TEXT("%s is a soil"), *Name), McpSoil::NamedSoil(Name, Soil) && Soil.Kphi.Lo > 0.0);
    }
    for (const FSoilRow& Row : SoilRows)
    {
        // plate: the closed form
        for (const FVector& P : {FVector(400.0, 60.0, 60.0), FVector(1500.0, 100.0, 50.0), FVector(80.0, 30.0, 40.0)})
        {
            const FBody B = SoilPlate(P.X, P.Y, P.Z);
            const double Bm = FMath::Min(P.Y, P.Z) / 100.0, Am = P.Y * P.Z * 1e-4, W = P.X * 980.0 * 1e-5;
            const double Closed = 100.0 * std::pow(W / ((Row.Kc / Bm + Row.Kphi) * Am), 1.0 / Row.N);
            const FSinkage S = Prove(SoilBox(Row.Kc, Row.Kphi, Row.N, 0.0, 10000.0), B);
            TestTrue(*FString::Printf(TEXT("%s plate %g kg: %.6f in [%.6f, %.6f]"), Row.Name, P.X, Closed, S.Z.Lo, S.Z.Hi), S.Z.Lo <= Closed && Closed <= S.Z.Hi && S.bBounded);
            TestTrue(*FString::Printf(TEXT("%s plate %g kg: narrow"), Row.Name, P.X), S.Z.Hi - S.Z.Lo <= 1e-6 * FMath::Max(1.0, Closed));
            // undamped from rest, the plate turns at (n + 1)^(1/n) times its rest sinkage: the deepest bound holds it, to 1%
            const FSinkage Shallow = Prove(SoilBox(Row.Kc, Row.Kphi, Row.N, 0.0, 200.0), B);
            const double Turn = std::pow(Row.N + 1.0, 1.0 / Row.N) * Closed;
            TestTrue(*FString::Printf(TEXT("%s plate %g kg: deepest %.4f holds the turn %.4f"), Row.Name, P.X, Shallow.DeepestCm, Turn), Turn <= Shallow.DeepestCm && Shallow.DeepestCm <= 1.01 * Turn + 0.01);
        }
        // wheel: fine quadrature between the sums, its root and the midpoint root inside the proof; Bekker at half load
        for (const FVector& P : {FVector(250.0, 40.0, 30.0), FVector(800.0, 50.0, 40.0), FVector(100.0, 30.0, 20.0)})
        {
            const FBody B = SoilWheel(P.X, P.Y, P.Z);
            const FSinkage S = Prove(SoilBox(Row.Kc, Row.Kphi, Row.N, 0.0, 10000.0), B);
            const double W = P.X * 980.0;
            for (const double Z : {0.2 * P.Y, 0.5 * P.Y, 0.05 * P.Y})
            {
                const FInterval Kc(Row.Kc), Kphi(Row.Kphi), N(Row.N), ZI(Z);
                const double Fine = FineWheel(P.Y, P.Z, Z, Row.Kc, Row.Kphi, Row.N);
                const double Left = WheelForce<FInterval>(P.Y, P.Z, ZI, Kc, Kphi, N, 0.0).Hi, Right = WheelForce<FInterval>(P.Y, P.Z, ZI, Kc, Kphi, N, 1.0).Lo;
                TestTrue(*FString::Printf(TEXT("%s wheel z %g: right %.4f <= fine %.4f <= left %.4f"), Row.Name, Z, Right, Fine, Left), Right <= Fine && Fine <= Left);
            }
            const double Exact = SoilRoot([&](double Z) { return FineWheel(P.Y, P.Z, Z, Row.Kc, Row.Kphi, Row.N); }, W, P.Y);
            TestTrue(*FString::Printf(TEXT("%s wheel %g kg: exact %.5f in [%.5f, %.5f]"), Row.Name, P.X, Exact, S.Z.Lo, S.Z.Hi), S.Z.Lo <= Exact && Exact <= S.Z.Hi);
            TestTrue(*FString::Printf(TEXT("%s wheel %g kg: midpoint %.5f inside"), Row.Name, P.X, S.Nominal), S.Z.Lo <= S.Nominal && S.Nominal <= S.Z.Hi);
            const double D = 2.0 * P.Y / 100.0, Bm = P.Z / 100.0, Half = 0.5 * W * 1e-5;
            const double Bekker = 100.0 * std::pow(3.0 * Half / ((3.0 - Row.N) * (Row.Kc + Bm * Row.Kphi) * std::sqrt(D)), 2.0 / (2.0 * Row.N + 1.0));
            TestTrue(*FString::Printf(TEXT("%s wheel %g kg: static %.4f vs Bekker at half load %.4f"), Row.Name, P.X, Exact, Bekker), FMath::Abs(Exact / Bekker - 1.0) <= 0.10);
        }
    }
    // random boxes: no sampled soil outside, random plates' closed forms inside
    FRandomStream Random(77);
    for (int32 K = 0; K < 40; ++K)
    {
        const FSoilRow& Row = SoilRows[K % 4];
        const double Spread = Random.FRandRange(0.01, 0.4);
        const FSpec Spec = SoilBox(Row.Kc, Row.Kphi, Row.N, Spread, 100000.0);
        const FBody B = K % 2 ? SoilWheel(Random.FRandRange(50.0, 900.0), Random.FRandRange(25.0, 60.0), Random.FRandRange(15.0, 45.0))
                              : SoilPlate(Random.FRandRange(50.0, 2000.0), Random.FRandRange(30.0, 150.0), Random.FRandRange(30.0, 150.0));
        const FSinkage S = Prove(Spec, B);
        if (!S.bBounded)
        {
            continue;
        }
        TestEqual(*FString::Printf(TEXT("box %d: samples outside"), K), S.Outside, 0);
        TestTrue(*FString::Printf(TEXT("box %d: seen inside"), K), S.Z.Lo <= S.SeenLo && S.SeenHi <= S.Z.Hi);
        if (B.Shape == EShape::Plate)
        {
            for (int32 J = 0; J < 8; ++J)
            {
                const double Kc = Random.FRandRange(Spec.Soil.Kc.Lo, Spec.Soil.Kc.Hi), Kphi = Random.FRandRange(Spec.Soil.Kphi.Lo, Spec.Soil.Kphi.Hi), N = Random.FRandRange(Spec.Soil.N.Lo, Spec.Soil.N.Hi);
                const double Bm = 2.0 * FMath::Min(B.Half.X, B.Half.Y) / 100.0, Am = 4.0 * B.Half.X * B.Half.Y * 1e-4;
                const double Closed = 100.0 * std::pow(B.MassKg * 980.0 * 1e-5 / ((Kc / Bm + Kphi) * Am), 1.0 / N);
                TestTrue(*FString::Printf(TEXT("box %d soil %d: %.5f in [%.5f, %.5f]"), K, J, Closed, S.Z.Lo, S.Z.Hi), S.Z.Lo <= Closed && Closed <= S.Z.Hi);
            }
        }
    }
    // a load the soil cannot carry within its depth: unbounded
    const FSinkage Deep = Prove(SoilBox(4.37, 196.72, 1.6, 0.0, 5.0), SoilPlate(2000.0, 30.0, 30.0));
    TestFalse(TEXT("2 t on a 30 cm plate in 5 cm of snow is unbounded"), Deep.bBounded);
    const FSinkage Axle = Prove(SoilBox(4.37, 196.72, 1.6, 0.0, 1000.0), SoilWheel(3000.0, 20.0, 10.0));
    TestFalse(TEXT("3 t on a small wheel in snow sinks past its axle"), Axle.bBounded);
    return true;
}

bool FMcpSoilRollingTest::RunTest(const FString& Parameters)
{
    using namespace McpSoil::SoilTesting;
    for (const double N : {3.0, 2.9})
    {
        McpSoil::FSpec Spec = SoilBox(30.0, 1500.0, N, 0.0, 10000.0);
        Spec.Bodies.Add(SoilWheel(250.0, 40.0, 30.0));
        const McpSoil::FSinkage S = McpSoil::Prove(Spec, Spec.Bodies[0]);
        FString Text;
        FJsonSerializer::Serialize(McpSoil::Report(Spec, {S}).ToSharedRef(), TJsonWriterFactory<>::Create(&Text));
        const bool bHas = Text.Contains(TEXT("\"bekkerRollingCm\""));
        TestFalse(*FString::Printf(TEXT("n %g: the reply holds no inf or nan"), N), Text.Contains(TEXT("inf")) || Text.Contains(TEXT("nan")));
        TestTrue(*FString::Printf(TEXT("n %g: the proof holds the wheel up"), N), S.bBounded && S.Z.Lo > 0.0);
        TestTrue(*FString::Printf(TEXT("n %g: Bekker's closed form %s"), N, N < 3.0 ? TEXT("given") : TEXT("left out")), bHas == (N < 3.0));
        TestTrue(*FString::Printf(TEXT("n %g: %g finite or -1"), N, S.BekkerRollingCm), N < 3.0 ? FMath::IsFinite(S.BekkerRollingCm) && S.BekkerRollingCm > 0.0 : S.BekkerRollingCm == -1.0);
    }
    return true;
}

bool FMcpSoilSettleTest::RunTest(const FString& Parameters)
{
    using namespace McpSoil::SoilTesting;
    struct FSettleRow
    {
        const TCHAR* Name;
        double MassKg, SideCm, Kc, Kphi, N, Spread, Seconds; // Seconds -1: not by the horizon
    };
    const FSettleRow Rows[] = {{TEXT("400 kg crate, US snow"), 400.0, 60.0, 4.37, 196.72, 1.6, 0.0, 0.70},
                               {TEXT("3 t pallet, Swedish snow 60%"), 3000.0, 100.0, 10.55, 66.08, 1.44, 0.6, 7.80},
                               {TEXT("4 t pallet, Swedish snow 70%"), 4000.0, 100.0, 10.55, 66.08, 1.44, 0.7, -1.0}};
    for (const FSettleRow& Row : Rows)
    {
        McpSoil::FSpec Spec = SoilBox(Row.Kc, Row.Kphi, Row.N, Row.Spread, 1000.0);
        Spec.Bodies.Add(SoilPlate(Row.MassKg, Row.SideCm, Row.SideCm));
        const McpSoil::FSinkage S = McpSoil::Prove(Spec, Spec.Bodies[0]);
        const TSharedPtr<FJsonObject> Out = McpSoil::Report(Spec, {S});
        TestTrue(*FString::Printf(TEXT("%s: bounded and no ringing"), Row.Name), S.bBounded && !McpSoil::Rings(S));
        if (Row.Seconds < 0.0)
        {
            TestEqual(*FString::Printf(TEXT("%s: does not settle by %.2f s"), Row.Name, McpSoil::SettleHorizon()), S.SettleSeconds, -1.0);
            TestFalse(*FString::Printf(TEXT("%s: settlesInGame false"), Row.Name), Out->GetBoolField(TEXT("settlesInGame")));
            continue;
        }
        // within two frames of the independent run
        TestTrue(*FString::Printf(TEXT("%s: settles in %.4f s, %.2f by the independent run"), Row.Name, S.SettleSeconds, Row.Seconds), FMath::Abs(S.SettleSeconds - Row.Seconds) <= 2.0 * McpSoil::FrameSeconds + 1e-9);
        TestTrue(*FString::Printf(TEXT("%s: settlesInGame"), Row.Name), Out->GetBoolField(TEXT("settlesInGame")));
    }
    TestEqual(TEXT("hold for 0.7 s: the 6 s floor"), McpSoil::HoldFor(0.7), 6.0);
    TestEqual(TEXT("hold for 7.8 s: 1.5 x 7.8 + 1, up to 13"), McpSoil::HoldFor(7.8), 13.0);
    TestEqual(TEXT("hold for the horizon: 60 s"), McpSoil::HoldFor(McpSoil::SettleHorizon()), 60.0);
    return true;
}

bool FMcpSoilGridTest::RunTest(const FString& Parameters)
{
    const double NaN = FMath::Sqrt(-1.0), Inf = HUGE_VAL;
    struct FGridRow
    {
        double X, Y, Cell;
        int32 Nx, Ny; // 0: refused
        const TCHAR* Says;
    };
    const FGridRow Rows[] = {{1000.0, 1000.0, 25.0, 40, 40, TEXT("")},
                             {2000.0, 2000.0, 25.0, 80, 80, TEXT("")},
                             {2001.0, 2000.0, 25.0, 0, 0, TEXT("81 x 80 cells")},
                             {100.0, 26843546225.0, 25.0, 0, 0, TEXT("4 x 1073741849 cells")},
                             {1e12, 1e12, 2.0, 0, 0, TEXT("500000000000 x 500000000000 cells")},
                             {0.0, 1000.0, 25.0, 0, 0, TEXT("0 x 40 cells")},
                             {NaN, 1000.0, 25.0, 0, 0, TEXT("cells")},
                             {Inf, 1000.0, 25.0, 0, 0, TEXT("cells")}};
    for (const FGridRow& Row : Rows)
    {
        int32 Nx = -1, Ny = -1;
        FString Why;
        const bool bMade = McpSoil::SoilGrid(FVector2D(Row.X, Row.Y), Row.Cell, Nx, Ny, Why);
        const FString Name = FString::Printf(TEXT("%g x %g cm at %g"), Row.X, Row.Y, Row.Cell);
        TestTrue(*(Name + TEXT(": made as it should be")), bMade == (Row.Nx > 0));
        if (Row.Nx > 0)
        {
            TestTrue(*FString::Printf(TEXT("%s: %d x %d"), *Name, Nx, Ny), Nx == Row.Nx && Ny == Row.Ny);
            continue;
        }
        TestTrue(*FString::Printf(TEXT("%s: says '%s' (%s)"), *Name, Row.Says, *Why), Why.Contains(Row.Says));
    }
    return true;
}
#endif
