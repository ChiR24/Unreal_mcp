// Copyright (c) 2025 EngineWire Contributors
//
// compile_weather_cycle's model (McpWeatherCycle.h): the sun's place by the hour, the day's weather states, and the
// values keyed at any hour. Pure.

#include "Domains/Environment/Weather/McpWeatherCycle.h"

#include "Math/RandomStream.h"

namespace McpWeatherCycle
{
namespace
{
const TCHAR* const Names[] = {TEXT("clear"), TEXT("overcast"), TEXT("rain"), TEXT("storm"), TEXT("fog"), TEXT("snow")};

double Smooth(double X)
{
    X = FMath::Clamp(X, 0.0, 1.0);
    return X * X * (3.0 - 2.0 * X);
}

// The states a state may turn into: a front comes in and goes out a step at a time.
TArray<EState> Neighbours(EState State)
{
    switch (State)
    {
    case EState::Clear: return {EState::Overcast};
    case EState::Overcast: return {EState::Clear, EState::Rain, EState::Fog, EState::Snow};
    case EState::Rain: return {EState::Overcast, EState::Storm};
    case EState::Storm: return {EState::Rain};
    default: return {EState::Overcast};
    }
}
} // namespace

const TCHAR* StateName(EState State)
{
    return State < EState::Count ? Names[static_cast<int32>(State)] : TEXT("");
}

EState StateNamed(const FString& Name)
{
    for (int32 Index = 0; Index < static_cast<int32>(EState::Count); ++Index)
    {
        if (Name.Equals(Names[Index], ESearchCase::IgnoreCase)) return static_cast<EState>(Index);
    }
    return EState::Count;
}

FLook LookOf(EState State)
{
    switch (State)
    {
    case EState::Overcast: return {0.25, 0.7, 0.02, false, false};
    case EState::Rain: return {0.1, 0.5, 0.04, true, false};
    case EState::Storm: return {0.03, 0.3, 0.06, true, false};
    case EState::Fog: return {0.3, 0.6, 0.25, false, false};
    case EState::Snow: return {0.2, 0.8, 0.05, false, true};
    default: return {1.0, 1.0, 0.01, false, false};
    }
}

FSun SunAt(double LatitudeDeg, int32 DayOfYear, double Hour)
{
    const double Declination = FMath::DegreesToRadians(23.44 * FMath::Sin(FMath::DegreesToRadians(360.0 / 365.0 * (284 + DayOfYear))));
    const double HourAngle = FMath::DegreesToRadians(15.0 * (Hour - 12.0));
    const double Lat = FMath::DegreesToRadians(LatitudeDeg);
    const double SinE = FMath::Sin(Lat) * FMath::Sin(Declination) + FMath::Cos(Lat) * FMath::Cos(Declination) * FMath::Cos(HourAngle);
    FSun Out;
    Out.ElevationDeg = FMath::RadiansToDegrees(FMath::Asin(FMath::Clamp(SinE, -1.0, 1.0)));
    // From south toward west, turned to from north toward east.
    const double FromSouth = FMath::Atan2(FMath::Sin(HourAngle), FMath::Cos(HourAngle) * FMath::Sin(Lat) - FMath::Tan(Declination) * FMath::Cos(Lat));
    Out.AzimuthDeg = FMath::Fmod(FMath::RadiansToDegrees(FromSouth) + 180.0 + 360.0, 360.0);
    return Out;
}

TArray<EState> States(const FCycleSpec& Spec)
{
    const int32 Count = FMath::Max(1, FMath::RoundToInt(24.0 / Spec.SegmentHours));
    TArray<EState> Out;
    if (Spec.Schedule.Num() > 0)
    {
        for (int32 Index = 0; Index < Count; ++Index) Out.Add(Spec.Schedule[Index % Spec.Schedule.Num()]);
        return Out;
    }
    const TArray<EState> Allowed = Spec.Allowed.Num() > 0 ? Spec.Allowed : TArray<EState>{EState::Clear, EState::Overcast, EState::Rain, EState::Storm, EState::Fog};
    FRandomStream Random(Spec.Seed);
    EState State = Allowed.Contains(EState::Clear) ? EState::Clear : Allowed[0];
    for (int32 Index = 0; Index < Count; ++Index)
    {
        Out.Add(State);
        TArray<EState> Next = Neighbours(State).FilterByPredicate([&Allowed](EState One) { return Allowed.Contains(One); });
        if (Next.Num() > 0 && Random.FRand() >= Spec.Persistence) State = Next[Random.RandRange(0, Next.Num() - 1)];
    }
    return Out;
}

FSample SampleAt(const FCycleSpec& Spec, const TArray<EState>& Day, double Hour)
{
    FSample Out;
    Out.Hour = Hour;
    Out.Sun = SunAt(Spec.LatitudeDeg, Spec.DayOfYear, Hour);
    // The weather either side of the nearest boundary, and how far into the next one the blend is.
    const int32 N = FMath::Max(1, Day.Num());
    const double S = 24.0 / N, B = FMath::Clamp(Spec.BlendHours, 0.0, S);
    const int32 Segment = FMath::Clamp(FMath::FloorToInt(Hour / S), 0, N) % N;
    const double Into = Hour - FMath::FloorToInt(Hour / S) * S;
    EState From = Day.Num() > 0 ? Day[Segment] : EState::Clear, To = From;
    double T = 0.0;
    if (B > 0.0 && Into > S - 0.5 * B)
    {
        To = Day[(Segment + 1) % N];
        T = Smooth((Into - (S - 0.5 * B)) / B);
    }
    else if (B > 0.0 && Into < 0.5 * B)
    {
        From = Day[(Segment + N - 1) % N];
        T = Smooth((Into + 0.5 * B) / B);
    }
    const FLook A = LookOf(From), C = LookOf(To);
    const FLook& Near = T >= 0.5 ? C : A;
    const double E = Out.Sun.ElevationDeg;
    Out.SunIntensity = E <= 0.0 ? 0.0 : Spec.SunLux * Smooth(E / 10.0) * FMath::Lerp(A.Sun, C.Sun, T);
    Out.Temperature = FMath::Lerp(2000.0, 6500.0, Smooth(E / 45.0));
    Out.SkyIntensity = Spec.SkyIntensity * (0.03 + 0.97 * Smooth((E + 6.0) / 16.0)) * FMath::Lerp(A.Sky, C.Sky, T);
    Out.FogDensity = FMath::Lerp(A.Fog, C.Fog, T);
    Out.bRain = Near.bRain;
    Out.bSnow = Near.bSnow;
    return Out;
}
TArray<double> KeyHours(const FCycleSpec& Spec, int32 Segments, double KeyMinutes, double& OutSunrise, double& OutSunset)
{
    TArray<double> Out;
    OutSunrise = OutSunset = -1.0;
    const double Step = FMath::Clamp(KeyMinutes, 1.0, 240.0) / 60.0;
    for (double Hour = 0.0; Hour < 24.0 - 1e-6; Hour += Step) Out.Add(Hour);
    Out.Add(24.0);
    for (int32 Index = 1; Index < Segments; ++Index) Out.Add(24.0 * Index / Segments);
    const auto Elevation = [&Spec](double Hour) { return SunAt(Spec.LatitudeDeg, Spec.DayOfYear, Hour).ElevationDeg; };
    for (double Hour = 0.0; Hour < 24.0 - 1e-6; Hour += 0.25)
    {
        double Lo = Hour, Hi = FMath::Min(24.0, Hour + 0.25);
        if ((Elevation(Lo) > 0.0) == (Elevation(Hi) > 0.0)) continue;
        const bool bRising = Elevation(Hi) > 0.0;
        for (int32 Halving = 0; Halving < 30; ++Halving)
        {
            const double Mid = 0.5 * (Lo + Hi);
            ((Elevation(Mid) > 0.0) == bRising ? Hi : Lo) = Mid;
        }
        // The last moment the sun is still down (rising) or already down (setting), named by which way it crosses: the
        // first crossing of the day is a sunset where the sun is up at midnight.
        (bRising ? OutSunrise : OutSunset) = Lo;
        Out.Add(Lo);
        Out.Add(Hi);
    }
    Out.Sort();
    TArray<double> Unique;
    for (const double Hour : Out)
    {
        if (Unique.Num() == 0 || Hour - Unique.Last() > 1e-5) Unique.Add(Hour);
    }
    return Unique;
}
} // namespace McpWeatherCycle
