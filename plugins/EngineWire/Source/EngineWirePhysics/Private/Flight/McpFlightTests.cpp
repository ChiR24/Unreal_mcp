// Copyright (c) 2025 EngineWire Contributors
//
// Known answers for the flight model: the Navion at sea level, 176 ft/s (5364 cm/s), whose modes are worked in
// R. C. Nelson, Flight Stability and Automatic Control (2nd ed., 1998), examples 4.2 and 5.2:
//   short period -2.51 +- 2.59i (with Cm_alphadot = -4.36), phugoid -0.0171 +- 0.213i,
//   Dutch roll -0.487 +- 2.335i, roll -8.43, spiral -0.0088.
// The model has no alpha-dot terms, so its short period is checked on its real part and a band for the frequency.
// Then the modes named by what they move, whatever their roots: a short period damped past critical (two real roots,
// equivalent damping 1.6) is still the short period and fails category A's maximum of 1.30, and a small weathercock
// derivative that splits the Dutch roll leaves four real lateral roots: the fastest the roll mode, the one moving
// sideslip least the spiral, the other two the split Dutch roll, judged by its equivalent damping and frequency.

#include "Flight/McpFlightProof.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpFlightTest, "EngineWire.Physics.Flight.Navion", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpFlightModesTest, "EngineWire.Physics.Flight.Modes", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
McpFlight::FAircraft Navion()
{
    McpFlight::FAircraft A;
    A.Mass = 1247.4;
    A.Ix = 14209000.0, A.Iy = 40675000.0, A.Iz = 47860000.0;
    A.Area = 170940.0, A.Chord = 173.7, A.Span = 1018.0;
    A.MaxThrust = 300000.0;
    A.CL0 = 0.41, A.CD0 = 0.0347705, A.K = 0.0906;
    return A;
}
} // namespace

bool FMcpFlightTest::RunTest(const FString& Parameters)
{
    using namespace McpFlight;
    const FAircraft A = Navion();
    const FTrim T = Trim(A, 5364.0);
    TestTrue(TEXT("the Navion trims for level flight at 5364 cm/s"), T.bTrimmed);
    TestTrue(TEXT("at a throttle inside its range"), T.Throttle > 0.0 && T.Throttle < 1.0);
    const FModes M = ModesAt(A, T);
    TestTrue(TEXT("five modes found"), M.bFound && M.Modes.Num() == 5);
    auto Near = [this, &M](const TCHAR* Name, double Re, double Im, double Tolerance) {
        const FMode* Mode = M.Find(Name);
        if (!TestNotNull(FString::Printf(TEXT("%s found"), Name), Mode))
        {
            return;
        }
        TestTrue(FString::Printf(TEXT("%s real part %.5g near %.5g"), Name, Mode->Re, Re), FMath::Abs(Mode->Re - Re) <= Tolerance * FMath::Abs(Re));
        TestTrue(FString::Printf(TEXT("%s imaginary part %.5g near %.5g"), Name, Mode->Im, Im), FMath::Abs(Mode->Im - Im) <= Tolerance * FMath::Max(FMath::Abs(Im), FMath::Abs(Re)));
    };
    Near(TEXT("dutch_roll"), -0.487, 2.335, 0.02);
    Near(TEXT("roll"), -8.43, 0.0, 0.02);
    Near(TEXT("spiral"), -0.0088, 0.0, 0.08);
    Near(TEXT("phugoid"), -0.0171, 0.213, 0.08);
    if (const FMode* Sp = M.Find(TEXT("short_period")))
    {
        TestTrue(TEXT("short period real part near -2.51"), FMath::Abs(Sp->Re + 2.51) <= 0.05);
        TestTrue(TEXT("short period frequency between 3.5 and 4.0 rad/s"), Sp->Frequency > 3.5 && Sp->Frequency < 4.0);
    }
    const FQualities Q = Judge(M, LimitsFor(TEXT('B')));
    TestEqual(TEXT("every mode inside MIL-F-8785C Level 1, category B"), Q.Failed.Num(), 0);

    // Almost no damping: outside Level 1, and the tuning moves the damping derivatives back inside it.
    FAircraft Loose = A;
    Loose.Cmq = -1.5, Loose.Clp = -0.06, Loose.Cnr = -0.012;
    TestTrue(TEXT("the loose aircraft fails Level 1"), Judge(ModesAt(Loose, Trim(Loose, 5364.0)), LimitsFor(TEXT('B'))).Failed.Num() > 0);
    const FTuning Tuned = TuneModes(Loose, 5364.0, LimitsFor(TEXT('B')), {Cmq, Clp, Cnr, Cnb, Clb});
    TestTrue(TEXT("tuned back inside Level 1"), Tuned.bMet);
    TestTrue(TEXT("by moving derivatives"), Tuned.Changed.Num() > 0);
    const FFrameBound Frame = FrameBound(M);
    TestEqual(TEXT("the roll mode sets the frame step bound"), Frame.Mode, FString(TEXT("roll")));
    TestTrue(FString::Printf(TEXT("the bound %.4g s is 2 / 8.43"), Frame.Seconds), FMath::Abs(Frame.Seconds - 2.0 / 8.4315) <= 0.01 * Frame.Seconds);
    return true;
}

bool FMcpFlightModesTest::RunTest(const FString& Parameters)
{
    using namespace McpFlight;
    // Cmq -99.31184: short period roots -20.217 and -2.491, equivalent damping 1.600
    FAircraft Over = Navion();
    Over.Cmq = -99.31184;
    const FModes M = ModesAt(Over, Trim(Over, 5364.0));
    const FMode* Sp = M.Find(TEXT("short_period"));
    if (TestNotNull(TEXT("the overdamped short period is still the short period"), Sp))
    {
        TestTrue(TEXT("a second-order mode of two real roots"), Sp->bSecondOrder && Sp->Im == 0.0);
        TestTrue(FString::Printf(TEXT("roots %.4g and %.4g"), Sp->Re, Sp->Re2), FMath::Abs(Sp->Re + 20.217) < 0.02 && FMath::Abs(Sp->Re2 + 2.4907) < 0.01);
        TestTrue(FString::Printf(TEXT("equivalent damping %.5g is 1.6"), Sp->Damping), FMath::Abs(Sp->Damping - 1.6) < 1e-3);
        // its damping gradient against a central difference of the model itself
        const double H = 1e-4;
        FAircraft Up = Over, Down = Over;
        Up.Cmq += H, Down.Cmq -= H;
        const FModes ModesUp = ModesAt(Up, Trim(Up, 5364.0)), ModesDown = ModesAt(Down, Trim(Down, 5364.0));
        const FMode* SpUp = ModesUp.Find(TEXT("short_period"));
        const FMode* SpDown = ModesDown.Find(TEXT("short_period"));
        if (SpUp && SpDown)
        {
            const double Difference = (SpUp->Damping - SpDown->Damping) / (2.0 * H);
            TestTrue(FString::Printf(TEXT("d(damping)/dCmq %.6g matches the difference %.6g"), Sp->Gradient[Cmq], Difference), FMath::Abs(Sp->Gradient[Cmq] - Difference) <= 1e-3 * FMath::Abs(Difference));
        }
    }
    const FMode* Phugoid = M.Find(TEXT("phugoid"));
    TestTrue(TEXT("and the phugoid stays the speed pair"), Phugoid && Phugoid->Im > 0.0 && Phugoid->Frequency < 0.2);
    const FQualities OverA = Judge(M, LimitsFor(TEXT('A')));
    TestTrue(TEXT("category A fails the short period's maximum damping"), OverA.Failed.ContainsByPredicate([](const FString& Each) { return Each.StartsWith(TEXT("short_period damping")); }));
    TestEqual(TEXT("and nothing else"), OverA.Failed.Num(), 1);
    FAircraft Tuned = Over;
    TestTrue(TEXT("tuning Cmq brings the split short period back inside category A"), TuneModes(Tuned, 5364.0, LimitsFor(TEXT('A')), {Cmq}).bMet);

    // Cnb 0.002, Cnr -0.2, Clb -0.01: lateral roots -8.309, -1.025, -0.4104, -0.1226
    FAircraft Split = Navion();
    Split.Cnb = 0.002, Split.Cnr = -0.2, Split.Clb = -0.01;
    const FModes L = ModesAt(Split, Trim(Split, 5364.0));
    TestEqual(TEXT("five modes"), L.Modes.Num(), 5);
    const FMode* Roll = L.Find(TEXT("roll"));
    TestTrue(TEXT("the roll mode is the fastest real root"), Roll && FMath::Abs(Roll->Re + 8.3087) < 0.01);
    const FMode* Spiral = L.Find(TEXT("spiral"));
    TestTrue(TEXT("the spiral is the slowest, the one moving sideslip least"), Spiral && FMath::Abs(Spiral->Re + 0.12256) < 0.001);
    const FMode* Dutch = L.Find(TEXT("dutch_roll"));
    if (TestNotNull(TEXT("the split Dutch roll"), Dutch))
    {
        TestTrue(FString::Printf(TEXT("roots %.4g and %.4g"), Dutch->Re, Dutch->Re2), FMath::Abs(Dutch->Re + 1.02537) < 0.002 && FMath::Abs(Dutch->Re2 + 0.41042) < 0.001);
        TestTrue(FString::Printf(TEXT("equivalent damping %.4g and frequency %.4g"), Dutch->Damping, Dutch->Frequency), FMath::Abs(Dutch->Damping - 1.1066) < 0.002 && FMath::Abs(Dutch->Frequency - 0.6487) < 0.002);
    }
    const FQualities CatA = Judge(L, LimitsFor(TEXT('A')));
    TestTrue(TEXT("category A fails the Dutch roll's frequency"), CatA.Failed.ContainsByPredicate([](const FString& Each) { return Each.StartsWith(TEXT("dutch_roll frequency")); }));
    TestEqual(TEXT("category B passes every mode"), Judge(L, LimitsFor(TEXT('B'))).Failed.Num(), 0);
    return true;
}
#endif
