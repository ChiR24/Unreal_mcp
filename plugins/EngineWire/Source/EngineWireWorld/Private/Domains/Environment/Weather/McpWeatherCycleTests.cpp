// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Environment/Weather/McpWeatherCycle.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpWeatherCycleTest, "EngineWire.Environment.WeatherCycle",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Known answers: at an equinox the noon sun stands at 90 degrees less the latitude and rises at six; at midsummer at 45
// degrees north it stands at 68.4 degrees, due south at noon and in the east in the morning. A schedule repeats over the
// day, the chain is the same for a seed and keeps to the states allowed, and full persistence keeps one state. The day
// loops: midnight at its end is midnight at its start. No sun lights below the horizon, and the keys hold sunrise,
// sunset and every boundary.
bool FMcpWeatherCycleTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpWeatherCycle;
    TestTrue(TEXT("equinox noon on the equator: overhead"), FMath::IsNearlyEqual(SunAt(0.0, 80, 12.0).ElevationDeg, 90.0, 1.5));
    TestTrue(TEXT("equinox noon at 45: 45 up"), FMath::IsNearlyEqual(SunAt(45.0, 80, 12.0).ElevationDeg, 45.0, 1.5));
    TestTrue(TEXT("equinox: on the horizon at six"), FMath::Abs(SunAt(45.0, 80, 6.0).ElevationDeg) < 1.5);
    const FSun Noon = SunAt(45.0, 172, 12.0);
    TestTrue(TEXT("midsummer noon at 45: 68.4 up"), FMath::IsNearlyEqual(Noon.ElevationDeg, 68.44, 0.5));
    TestTrue(TEXT("due south at noon"), FMath::IsNearlyEqual(Noon.AzimuthDeg, 180.0, 0.5));
    const FSun Morning = SunAt(45.0, 172, 9.0);
    TestTrue(TEXT("in the east in the morning"), Morning.AzimuthDeg > 60.0 && Morning.AzimuthDeg < 180.0);
    TestTrue(TEXT("down at midnight"), SunAt(45.0, 172, 0.0).ElevationDeg < 0.0);

    FCycleSpec Spec;
    Spec.Schedule = {EState::Clear, EState::Rain};
    const TArray<EState> Repeated = States(Spec);
    TestTrue(TEXT("eight 3 h segments, the schedule repeated"), Repeated.Num() == 8 && Repeated[2] == EState::Clear && Repeated[7] == EState::Rain);
    Spec.Schedule.Reset();
    Spec.Seed = 7;
    TestTrue(TEXT("the same chain for a seed"), States(Spec) == States(Spec));
    Spec.Allowed = {EState::Clear, EState::Overcast};
    Spec.Persistence = 0.0;
    bool bKept = true;
    for (const EState State : States(Spec)) bKept &= State == EState::Clear || State == EState::Overcast;
    TestTrue(TEXT("only the states allowed"), bKept);
    Spec.Persistence = 1.0;
    Spec.Allowed.Reset();
    bool bClear = true;
    for (const EState State : States(Spec)) bClear &= State == EState::Clear;
    TestTrue(TEXT("full persistence keeps clear"), bClear);

    Spec.Schedule = {EState::Rain, EState::Clear, EState::Clear, EState::Fog};
    Spec.SegmentHours = 6.0;
    const TArray<EState> Day = States(Spec);
    const FSample Midnight = SampleAt(Spec, Day, 0.0), End = SampleAt(Spec, Day, 24.0);
    TestTrue(TEXT("the day loops"), FMath::IsNearlyEqual(Midnight.FogDensity, End.FogDensity) && Midnight.bRain == End.bRain && FMath::IsNearlyEqual(Midnight.SkyIntensity, End.SkyIntensity));
    TestEqual(TEXT("no sun at midnight"), Midnight.SunIntensity, 0.0);
    TestTrue(TEXT("rain in its segment"), SampleAt(Spec, Day, 3.0).bRain && !SampleAt(Spec, Day, 9.0).bRain);
    TestTrue(TEXT("the full clear sun at noon"), FMath::IsNearlyEqual(SampleAt(Spec, Day, 12.0).SunIntensity, Spec.SunLux, 1e-6));
    TestTrue(TEXT("fog thickens into the fog segment"), SampleAt(Spec, Day, 21.0).FogDensity > SampleAt(Spec, Day, 15.0).FogDensity);
    TestTrue(TEXT("the blend is half way at a boundary"), FMath::IsNearlyEqual(SampleAt(Spec, Day, 18.0).FogDensity, 0.5 * (LookOf(EState::Clear).Fog + LookOf(EState::Fog).Fog), 1e-9));

    double Sunrise = -1.0, Sunset = -1.0;
    const TArray<double> Hours = KeyHours(Spec, Day.Num(), 30.0, Sunrise, Sunset);
    TestTrue(TEXT("a sunrise before a sunset"), Sunrise > 0.0 && Sunset > Sunrise);
    TestTrue(TEXT("from midnight to midnight"), Hours[0] == 0.0 && Hours.Last() == 24.0);
    TestTrue(TEXT("each boundary keyed"), Hours.Contains(6.0) && Hours.Contains(12.0) && Hours.Contains(18.0));
    bool bDark = true;
    for (const double Hour : Hours) bDark &= SampleAt(Spec, Day, Hour).Sun.ElevationDeg > 0.0 || SampleAt(Spec, Day, Hour).SunIntensity == 0.0;
    TestTrue(TEXT("no key lights the sun while it is down"), bDark);
    return true;
}
#endif
