// Copyright (c) 2025 EngineWire Contributors

#include "Foundation/Solvers/Validated/McpDualTune.h"
#include "Foundation/Solvers/Validated/McpTaylorFlow.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpValidatedTest, "EngineWire.Foundation.Solvers.Validated.KnownAnswers",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
using namespace McpValidated;

/** The model's value at one point of its box: the polynomial over a box of zero width, plus the remainder. */
FInterval At(const FTaylorModel& Model, const TArray<double>& Point)
{
    TArray<FInterval> Box;
    for (const double Each : Point)
    {
        Box.Add(FInterval(Each));
    }
    return Model.BoundOver(Box);
}
} // namespace

// Known answers for the validated-numerics engine the physics compilers share.
bool FMcpValidatedTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    // Intervals: a crest inside the interval is kept; division by an interval holding 0 is the whole line.
    const FInterval S = Sin(FInterval(0.5, 2.0));
    TestTrue(TEXT("sine over [0.5, 2] reaches its crest"), S.Hi == 1.0 && S.Contains(std::sin(0.5)) && S.Lo <= std::sin(0.5));
    TestFalse(TEXT("1 / [-1, 1] is unbounded"), Inverse(FInterval(-1.0, 1.0)).IsFinite());

    // Taylor models: sin^2 + cos^2 stays 1 across [0.3, 1.3] where intervals alone would spread to [0, 2].
    const FTaylorModel X = FTaylorModel::Variable(2, 10, 0, 0.8, 0.5);
    const FInterval One = (Sqr(Sin(X)) + Sqr(Cos(X))).Bound();
    TestTrue(TEXT("sin^2 + cos^2 within 1e-6 of 1"), One.Contains(1.0) && One.Width() < 1e-6);
    const FInterval Naive = Sqr(Sin(FInterval(0.3, 1.3))) + Sqr(Cos(FInterval(0.3, 1.3)));
    TestTrue(TEXT("plain intervals are far looser"), Naive.Width() > 0.5);
    // The enclosure holds the true value at every sampled point of a nested function.
    const FTaylorModel Small = FTaylorModel::Variable(2, 8, 0, 0.4, 0.1);
    const FTaylorModel F = Exp(Sin(Small) * Small) * Inverse(Sqrt(Small + 1.0));
    bool bHolds = true;
    for (int32 Sample = 0; Sample <= 40; ++Sample)
    {
        const double U = -1.0 + Sample / 20.0;
        const double Arg = 0.4 + 0.1 * U;
        bHolds = bHolds && At(F, {U, 0.0}).Contains(std::exp(std::sin(Arg) * Arg) / std::sqrt(Arg + 1.0));
    }
    TestTrue(TEXT("exp(sin(x) x) / sqrt(x + 1) is enclosed at 41 points"), bHolds);
    TestTrue(TEXT("and tightly"), F.Rem.Width() < 1e-9);
    // atan, the tyre slip angle: enclosed on either side of 0 and far from it, where its derivative is small.
    bool bAtan = true;
    for (const double Centre : {-3.0, -0.2, 0.0, 0.3, 2.5, 10.0})
    {
        const FTaylorModel Slip = Atan(FTaylorModel::Variable(2, 6, 0, Centre, 0.05));
        bAtan = bAtan && Slip.Rem.Width() < 1e-7;
        for (int32 Sample = 0; Sample <= 40; ++Sample)
        {
            const double U = -1.0 + Sample / 20.0;
            bAtan = bAtan && At(Slip, {U, 0.0}).Contains(std::atan(Centre + 0.05 * U));
        }
    }
    TestTrue(TEXT("atan(x) is enclosed tightly at 41 points about six centres"), bAtan);

    // Validated flow: the harmonic oscillator over one period comes back to its start, for every start in the box.
    const TArray<FTaylorModel> Oscillator = {FTaylorModel::Variable(2, 8, 0, 1.0, 0.01), FTaylorModel::Constant(2, 8, 0.0)};
    FFlowSettings Settings;
    Settings.Order = 8;
    Settings.Step = 0.3;
    const FFlowResult Period = Flow(Oscillator, [](const TArray<FTaylorModel>& X, TArray<FTaylorModel>& R) { R = {X[1], -X[0]}; }, 2.0 * Pi,
                                    Settings, [](const FFlowStep&) { return true; });
    TestTrue(TEXT("the oscillator's period is proved"), Period.bProved);
    if (Period.Final.Num() == 2)
    {
        const FInterval Back = Period.Final[0].Bound();
        TestTrue(TEXT("x returns to [0.99, 1.01]"), Back.Contains(FInterval(0.99, 1.01)) && Back.Width() < 0.0201);
        TestTrue(TEXT("v returns to 0 within 1e-4"), Period.Final[1].Bound().Mag() < 1e-4);
    }

    // Kepler: a circular orbit with every state uncertain by 1e-3 is proved for one revolution (shrink wrapping keeps
    // the remainder from compounding), never closer to the centre than 0.99.
    const int32 N = 5;
    const TArray<FTaylorModel> Orbit = {FTaylorModel::Variable(N, 6, 0, 1.0, 1e-3), FTaylorModel::Variable(N, 6, 1, 0.0, 1e-3),
                                        FTaylorModel::Variable(N, 6, 2, 0.0, 1e-3), FTaylorModel::Variable(N, 6, 3, 1.0, 1e-3)};
    Settings.Order = 6;
    Settings.Step = 0.1;
    Settings.MaxStep = 0.15;
    double Closest = HUGE_VAL;
    const FFlowResult Revolution = Flow(
        Orbit,
        [](const TArray<FTaylorModel>& X, TArray<FTaylorModel>& R) {
            const FTaylorModel InvR = Inverse(Sqrt(X[0] * X[0] + X[1] * X[1]));
            const FTaylorModel InvR3 = InvR * InvR * InvR;
            R = {X[2], X[3], -X[0] * InvR3, -X[1] * InvR3};
        },
        2.0 * Pi, Settings,
        [&Closest](const FFlowStep& Step) {
            Closest = FMath::Min(Closest, Sqrt(Sqr(Step.Models[0]) + Sqr(Step.Models[1])).Bound().Lo);
            return true;
        });
    TestTrue(TEXT("one revolution proved"), Revolution.bProved && Revolution.Wraps > 0);
    TestTrue(TEXT("the orbit stays outside r = 0.99"), Closest > 0.99);
    if (Revolution.Final.Num() == 4)
    {
        TestTrue(TEXT("and comes back to x = 1"), Revolution.Final[0].Bound().Contains(1.0) && Revolution.Final[0].Bound().Width() < 0.02);
    }

    // Dual-number tuning: y = a exp(b x) fitted to exact data gives a = 2.5, b = -1.3; Newton on Kepler's equation.
    const FTuneResult Fit = Tune({{TEXT("a"), 1.0, 0.0, 10.0}, {TEXT("b"), 0.0, -5.0, 5.0}}, [](const TArray<FDual>& P, TArray<FDual>& R) {
        R.Reset();
        for (int32 Index = 0; Index < 10; ++Index)
        {
            const double Xi = 0.1 * Index;
            R.Add(P[0] * Exp(P[1] * Xi) - 2.5 * std::exp(-1.3 * Xi));
        }
    });
    TestTrue(TEXT("the fit converges to a = 2.5, b = -1.3"),
             Fit.bConverged && FMath::Abs(Fit.Values[0] - 2.5) < 1e-7 && FMath::Abs(Fit.Values[1] + 1.3) < 1e-7);
    TArray<double> E = {1.0};
    TestTrue(TEXT("Kepler's equation M = E - e sin E, M = 1, e = 0.5"),
             SolveNewton(E, [](const TArray<FDual>& P, TArray<FDual>& R) { R = {P[0] - 0.5 * Sin(P[0]) - 1.0}; }) && FMath::Abs(E[0] - 1.4987011335179) < 1e-12);
    return true;
}
#endif
