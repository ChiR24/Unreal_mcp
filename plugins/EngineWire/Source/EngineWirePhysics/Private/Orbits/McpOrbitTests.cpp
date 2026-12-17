// Copyright (c) 2025 EngineWire Contributors
//
// Known answers for the orbit compiler.
//   Kepler       E for M = E - e sin E against a 40-digit reference (bisection in mpmath) at e = 0.995, 0.999 and
//                0.999999, near periapsis where a Newton loop from E = M stalls or lands on the wrong side, and far
//                from it; and the reduction of M by whole turns.
//   ProofBudget  the clearance proof stops at its segment budget and at its deadline, however long the span, and says
//                which; the audit reports the spent budget.

#include "Orbits/McpOrbitAudit.h"
#include "Orbits/McpOrbitProof.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpOrbitKeplerTest, "EngineWire.Physics.Orbits.Kepler", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpOrbitProofBudgetTest, "EngineWire.Physics.Orbits.ProofBudget", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
struct FOrbitTestKepler
{
    double Ecc, Mean, Reference; // e, M, the reference E
};

// The reference E, to more digits than a double holds, from bisection at 40 digits.
const FOrbitTestKepler OrbitTestKeplerTable[] = {
    {0.995, 1e-09, 0.000000199999999999734501487},
    {0.995, 1e-06, 0.000199999734667723031705},
    {0.995, 0.031, 0.55699250845937820996},
    {0.995, 0.04, 0.610016929870037115529},
    {0.995, 0.043, 0.625888472712443767925},
    {0.995, 0.0685, 0.737793713992987838185},
    {0.995, -0.0435, -0.628461019810017759729},
    {0.995, 0.5, 1.49190526528993340947},
    {0.995, 3.0, 3.07058914431494273841},
    {0.999, 1e-12, 0.000000000999999999999998925208},
    {0.999, 1e-07, 0.0000999998335008316518676},
    {0.999, 0.0047, 0.29834017080447716893},
    {0.999, 0.007, 0.342620101295665784953},
    {0.999, 0.0125, 0.418316133144875463449},
    {0.999, -0.007, -0.342620101295665784953},
    {0.999, 0.3, 1.24712657224246204083},
    {0.999999, 1e-15, 0.00000000099999999997107774669},
    {0.999999, 1e-09, 0.000884622286552837438642},
    {0.999999, 2e-06, 0.0228071317699270943343},
    {0.999999, 1.2e-05, 0.0415548098825653868354},
    {0.999999, 0.0003, 0.121657641870638467955},
    {0.999999, -2e-06, -0.0228071317699270943343},
    {0.999999, 0.05, 0.67452858869239523271},
};

/** A body about Parent on a circle of radius A (cm) in the plane tilted by Incl, starting at mean anomaly M0. */
McpOrbit::FBody OrbitTestBody(const TCHAR* Name, int32 Parent, double A, double ParentMu, double Incl, double M0, double RadiusCm)
{
    McpOrbit::FBody Body;
    Body.Actor = Name;
    Body.Parent = Parent;
    Body.El.A = A;
    Body.El.I = Incl;
    Body.El.M0 = M0;
    Body.ParentMu = ParentMu;
    Body.RadiusCm = RadiusCm;
    McpOrbit::Shape(Body);
    return Body;
}

/** The live suite's kind of system: a planet with a moon, and an outer planet, about a centre. */
McpOrbit::FSystem OrbitTestSystem()
{
    McpOrbit::FSystem System;
    System.Centre = TEXT("Sun");
    System.CentreMu = 2.7e9;
    System.CentreRadiusCm = 500.0;
    McpOrbit::FBody Planet = OrbitTestBody(TEXT("Planet"), INDEX_NONE, 3000.0, System.CentreMu, 0.0, 0.0, 50.0);
    Planet.Mu = 1.6e8;
    System.Bodies.Add(Planet);
    System.Bodies.Add(OrbitTestBody(TEXT("Moon"), 0, 350.0, Planet.Mu, 0.3, 1.0, 10.0));
    System.Bodies.Add(OrbitTestBody(TEXT("Outer"), INDEX_NONE, 6000.0, System.CentreMu, 0.1, 2.0, 50.0));
    return System;
}
} // namespace

bool FMcpOrbitKeplerTest::RunTest(const FString& Parameters)
{
    for (const FOrbitTestKepler& Row : OrbitTestKeplerTable)
    {
        // the position (a (cos E - e), b sin E) moves at most a per radian of E, so E's error bounds the position's
        const double Ecc = McpOrbit::EccentricAnomaly(Row.Mean, Row.Ecc);
        TestTrue(FString::Printf(TEXT("e %.6f, M %.3g: E %.17g within 1e-15 of %.17g"), Row.Ecc, Row.Mean, Ecc, Row.Reference), FMath::Abs(Ecc - Row.Reference) <= 1e-15);
    }
    // whole turns: M + 2 pi k gives M's E (the sum itself is rounded, to about 1e-12 at k = 1000)
    for (const double Mean : {1.0, -2.5, 0.3})
    {
        const double Base = McpOrbit::EccentricAnomaly(Mean, 0.5);
        for (const double Turns : {1.0, 7.0, 100.0, 1000.0, -1000.0})
        {
            const double Ecc = McpOrbit::EccentricAnomaly(Mean + 2.0 * McpValidated::Pi * Turns, 0.5);
            TestTrue(FString::Printf(TEXT("M %.2f plus %.0f turns: E %.15g, %.15g without them"), Mean, Turns, Ecc, Base), FMath::Abs(Ecc - Base) <= 1e-11);
        }
    }
    // an exact circle and a reflected mean anomaly
    TestTrue(TEXT("e 0: E is M"), FMath::Abs(McpOrbit::EccentricAnomaly(1.25, 0.0) - 1.25) <= 1e-15);
    TestTrue(TEXT("E(-M) is -E(M)"), McpOrbit::EccentricAnomaly(-0.7, 0.9) == -McpOrbit::EccentricAnomaly(0.7, 0.9));
    return true;
}

bool FMcpOrbitProofBudgetTest::RunTest(const FString& Parameters)
{
    using McpOrbit::FClearance;
    const McpOrbit::FSystem System = OrbitTestSystem();
    const McpPhysicsLatent::FDeadline Ample(60.0);

    // a span of 1e9 s is 5e7 of the moon's periods: the budget, not the span, bounds the work
    const double Began = FPlatformTime::Seconds();
    const FClearance Long = McpOrbit::ProveClearance(System, 1, 2, 0.0, 1.0e9, 60.0, 12, 64, Ample);
    TestTrue(TEXT("a span past the segment budget is unproved"), Long.Verdict == FClearance::EVerdict::Unproved);
    TestTrue(TEXT("stopped by the segment budget"), Long.Limit == FClearance::ELimit::Segments);
    TestEqual(TEXT("after exactly the 64 segments it may take"), Long.Segments, 64);
    // the 64 segments' interval sums take about 5 s; the span's own cuts would take hours, and the 60 s deadline
    // was not what stopped it (checked above), so half of that deadline leaves the time measured here ample room
    const double Took = FPlatformTime::Seconds() - Began;
    TestTrue(FString::Printf(TEXT("in seconds (%.1f s), not in the hours the span would take"), Took), Took < 30.0);

    // a deadline already passed: nothing is proved and the time budget is named
    const FClearance Late = McpOrbit::ProveClearance(System, 1, 2, 0.0, 1.0e9, 60.0, 12, 1000000, McpPhysicsLatent::FDeadline(0.0));
    TestTrue(TEXT("a passed deadline is unproved"), Late.Verdict == FClearance::EVerdict::Unproved);
    TestTrue(TEXT("stopped by the deadline"), Late.Limit == FClearance::ELimit::Time);
    TestEqual(TEXT("before any segment"), Late.Segments, 0);

    // the same pair over one period of the outer planet, with budget to spare, is proved
    const double Outer = 2.0 * McpValidated::Pi / System.Bodies[2].N;
    const FClearance Short = McpOrbit::ProveClearance(System, 1, 2, 0.0, Outer, 60.0, 12, 20000, Ample);
    TestTrue(TEXT("the moon and the outer planet are proved apart over one period"), Short.Verdict == FClearance::EVerdict::Proved);
    TestTrue(TEXT("by a bound no larger than the closest instant computed"), Short.LeastLo >= 60.0 && Short.LeastLo <= Short.AtDistance);

    // the audit shares the budget out among its pairs and says it was spent
    McpOrbit::FAuditOptions Options;
    Options.SpanSeconds = 1.0e6;
    Options.MaxSegments = 50;
    const TSharedPtr<FJsonObject> Audit = McpOrbit::AuditSystem(System, Options, Ample);
    TestEqual(TEXT("the audit is unproved"), Audit->GetStringField(TEXT("verdict")), FString(TEXT("unproved")));
    TestEqual(TEXT("the segment budget was spent"), Audit->GetStringField(TEXT("budgetSpent")), FString(TEXT("maxSegments")));
    TestTrue(TEXT("within the segment budget"), Audit->GetNumberField(TEXT("clearanceSegments")) <= 50.0);
    TestEqual(TEXT("the budget is reported"), Audit->GetNumberField(TEXT("maxSegments")), 50.0);
    const TArray<TSharedPtr<FJsonValue>>& Pairs = Audit->GetArrayField(TEXT("pairs"));
    TestTrue(TEXT("the moon's pairs are proved in time"), Pairs.Num() >= 2);
    for (const TSharedPtr<FJsonValue>& Pair : Pairs)
    {
        const TSharedPtr<FJsonObject> Row = Pair->AsObject();
        TestEqual(*FString::Printf(TEXT("%s and %s: stopped by maxSegments"), *Row->GetStringField(TEXT("a")), *Row->GetStringField(TEXT("b"))), Row->GetStringField(TEXT("limit")),
                  FString(TEXT("maxSegments")));
    }
    return true;
}
#endif
