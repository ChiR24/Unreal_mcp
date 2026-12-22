// Copyright (c) 2025 EngineWire Contributors
//
// compile_weather_surfaces's keepPlayTest planned before anything is written (McpWeatherProbe.h): refused for a caller
// that may not see what sets the sky plane (the probes would hold its height), probe patches chosen on covered and
// exposed sites, then the probes' labels, Blueprint and places (McpWeatherProbeOwn.cpp).

#include "Weather/McpWeatherProbe.h"

#include "Engine/World.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "GameFramework/Actor.h"

namespace McpWeather
{
namespace
{
/** Up to Count of Pool, each the farthest from those already taken (the first the largest) of those whose patch Fits. */
TArray<int32> ProbeSpread(const FField& Field, TArray<int32> Pool, int32 Count, TFunctionRef<bool(const FSite&)> Fits)
{
    TArray<int32> Out;
    Pool.Sort([&Field](int32 A, int32 B) { return Field.Sites[A].Area > Field.Sites[B].Area; });
    while (Out.Num() < Count && Pool.Num() > 0)
    {
        int32 Best = 0;
        double BestD = -1.0;
        for (int32 K = 0; K < Pool.Num(); ++K)
        {
            double D = Out.Num() == 0 ? 0.0 : TNumericLimits<double>::Max();
            for (const int32 Taken : Out)
            {
                D = FMath::Min(D, FVector::DistSquared(Field.Sites[Pool[K]].Pos, Field.Sites[Taken].Pos));
            }
            if (D > BestD)
            {
                Best = K, BestD = D;
            }
        }
        if (Fits(Field.Sites[Pool[Best]]))
        {
            Out.Add(Pool[Best]);
        }
        Pool.RemoveAtSwap(Best);
    }
    return Out;
}

} // namespace

int32 ProbeIndex(const FString& Label, const FString& Prefix)
{
    // n as a probe's label prints it: digits, no sign, no leading zero
    const int32 From = Prefix.Len() + 1;
    if (Label.Len() <= From || Label.Len() > From + 9 || !Label.StartsWith(Prefix + TEXT("_"), ESearchCase::IgnoreCase)
        || (Label[From] == TEXT('0') && Label.Len() > From + 1))
    {
        return -1;
    }
    for (int32 I = From; I < Label.Len(); ++I)
    {
        if (!FChar::IsDigit(Label[I]))
        {
            return -1;
        }
    }
    return FCString::Atoi(*Label + From);
}

bool PlanProbes(const TSharedPtr<FJsonObject>& Payload, UWorld& World, const FPrecip& Precip, const FSampling& Sampling, const FField& Field, FProbeTest& Test,
                FString& Why, FString& Code)
{
    Test.bKeep = GetJsonBoolField(Payload, TEXT("keepPlayTest"), false);
    if (!Test.bKeep)
    {
        return true;
    }
    // each probe starts its flakes on the sky plane and holds its height, the top of what sets it: a caller that may not
    // see that geometry is not given it
    if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(Field.SkyBy))
    {
        Why = TEXT("geometry outside this caller's paths sets the sky plane the probes' flakes would start on, and each probe would hold its height: compile without keepPlayTest");
        Code = TEXT("PATH_NOT_PERMITTED");
        return false;
    }
    // covered and exposed patches facing up, spread over the level: the exposed ones those with most of a share to get
    // wrong (nearest half exposed) and the most exposed
    TArray<int32> Covered, Partial, Open;
    for (int32 I = 0; I < Field.Sites.Num(); ++I)
    {
        const FSite& S = Field.Sites[I];
        if (S.Normal.Z >= 0.7 && FMath::Sqrt(S.Area) >= 10.0)
        {
            (S.Exposure == 0.0 ? Covered : S.Exposure < 0.9 ? Partial : Open).Add(I);
        }
    }
    Partial.Sort([&Field](int32 A, int32 B) { return FMath::Abs(Field.Sites[A].Exposure - 0.5) < FMath::Abs(Field.Sites[B].Exposure - 0.5); });
    Partial.SetNum(FMath::Min(Partial.Num(), 64));
    // a patch that hangs past its surface's edge has flakes aimed at nothing: they would count as stopped
    const auto Fits = [&World, &Field, &Sampling](const FSite& Site) { return PatchOnSurface(World, Field, Site, Sampling.Channel); };
    // an exposed one, that no actor the sky test passed through shelters in the running game
    const auto Clear = [&](const FSite& Site) { return Fits(Site) && FlightsClear(Precip, Field, Site, Sampling.Channel); };
    Test.Chosen = ProbeSpread(Field, Covered, FMath::Clamp(GetJsonIntField(Payload, TEXT("probesCovered"), 2), 0, 6), Fits);
    Test.Chosen.Append(ProbeSpread(Field, Partial, FMath::Clamp(GetJsonIntField(Payload, TEXT("probesPartial"), 2), 0, 6), Clear));
    Test.Chosen.Append(ProbeSpread(Field, Open, 1, Clear));
    if (Test.Chosen.Num() == 0)
    {
        Why = TEXT("no upward-facing site can hold a probe: each is too small for a probe patch wholly on its surface, or exposed where a flake's path meets an actor the sky test passes through (skyIgnore, or the rim of a sky dome), which the running game still has");
        Code = TEXT("NO_PROBES");
        return false;
    }
    Test.Flakes = FMath::Clamp(GetJsonIntField(Payload, TEXT("probeFlakes"), 100), 10, 1000);
    Test.Hold = FMath::Clamp(GetJsonNumberField(Payload, TEXT("playTestHoldSeconds"), 6.0), 2.0, 60.0);
    Test.Prefix = GetJsonStringField(Payload, TEXT("probePrefix"), TEXT("WeatherProbe"));
    Test.Prefix = Test.Prefix.IsEmpty() ? FString(TEXT("WeatherProbe")) : Test.Prefix;
    // the probes' labels, their Blueprint (the flake count is its class default) and where each goes, as a director's
    return PlanProbePlaces(World, GetJsonStringField(Payload, TEXT("probeBlueprintPath")), Test, Why, Code);
}
} // namespace McpWeather
