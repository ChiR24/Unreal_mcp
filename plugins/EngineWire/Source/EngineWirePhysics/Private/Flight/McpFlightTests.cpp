// Copyright (c) 2025 EngineWire Contributors
//
// Known answers for the flight model: the Navion at sea level, 176 ft/s (5364 cm/s), whose modes are worked in
// R. C. Nelson, Flight Stability and Automatic Control (2nd ed., 1998), examples 4.2 and 5.2:
//   short period -2.51 +- 2.59i (with Cm_alphadot = -4.36), phugoid -0.0171 +- 0.213i,
//   Dutch roll -0.487 +- 2.335i, roll -8.43, spiral -0.0088.
// The model has no alpha-dot terms, so its short period is checked on its real part and a band for the frequency.

#include "Flight/McpFlightProof.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpFlightTest, "EngineWire.Physics.Flight", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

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
    return true;
}
#endif
