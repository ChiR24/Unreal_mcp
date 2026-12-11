// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Weather/McpWeather.h"

class AActor;
class UBlueprint;

// The weather probe (McpWeatherProbe.cpp): an Actor Blueprint of plain engine nodes placed on a surface patch (its
// location the patch's middle, its up the surface normal, the patch HalfCm either way along its forward and right).
// Each tick it drops ProbeFlakes flakes as the precipitation falls: a direction drawn uniformly (in solid angle) from the flutter cone,
// a point drawn uniformly on the patch, the flake started on the sky plane above that point and traced down to it by
// the running game's own collision; ProbeLanded counts those that reach their point (within LandCm), ProbeFraction is
// landed over launched. compile_weather_surfaces with keepPlayTest places probes on covered and exposed sites and keeps
// a Play test: a covered patch never gets a flake, an exposed one gets the share the compile predicts.
namespace McpWeather
{
inline const TCHAR* const ProbeTag = TEXT("EngineWire weather probe");
inline constexpr double LandCm = 3.0;

namespace ProbeVars
{
inline const TCHAR* const Sky = TEXT("ProbeSky");
inline const TCHAR* const SkyX = TEXT("ProbeSkyX"); // two unit vectors across the sky direction
inline const TCHAR* const SkyY = TEXT("ProbeSkyY");
inline const TCHAR* const CosCone = TEXT("ProbeCosCone");
inline const TCHAR* const SkyZ = TEXT("ProbeSkyZ");
inline const TCHAR* const HalfCm = TEXT("ProbeHalfCm");
inline const TCHAR* const Flakes = TEXT("ProbeFlakes");
inline const TCHAR* const Point = TEXT("ProbePoint");
inline const TCHAR* const Dir = TEXT("ProbeDir");
inline const TCHAR* const CosT = TEXT("ProbeCosT");
inline const TCHAR* const Turn = TEXT("ProbeTurn");
inline const TCHAR* const Launched = TEXT("ProbeLaunched");
inline const TCHAR* const Landed = TEXT("ProbeLanded");
inline const TCHAR* const Fraction = TEXT("ProbeFraction");
} // namespace ProbeVars

/** A probe patch and what the compile predicts for it. */
struct FProbe
{
    FVector Pos = FVector::ZeroVector, Normal = FVector::UpVector;
    double HalfCm = 10.0;
    double Predicted = 0.0;  // the share of flakes aimed at the patch that land there
    double SpreadVar = 0.0;  // the prediction's own variance
    double SiteExposure = 0.0;
    bool bCovered = false;
};

/** The share of flakes aimed at Probe's patch that land on their point, by the same flight the probe flies. */
void PredictProbe(const UWorld& World, const FPrecip& Precip, double SkyZ, int32 Channel, FProbe& Probe);

/** The probe's recipe for McpBlueprintBehaviour::Author. */
TSharedPtr<FJsonObject> ProbeRecipe(int32 Flakes);

/** compile_weather_surfaces's keepPlayTest, from the sites chosen to the Play test's facts. */
struct FProbeTest
{
    bool bKeep = false;
    TArray<int32> Chosen; // the sites the probes go on
    int32 Flakes = 100;
    double Hold = 6.0;
    FString Path;
    UBlueprint* Blueprint = nullptr;
    TArray<FString> Facts;
};

/** Before anything is written: with keepPlayTest the probe sites, chosen on covered and exposed sites, and the probe
 *  Blueprint's path checked. False with Why, Code (NO_PROBES, NOT_AN_ACTOR_BLUEPRINT, the path's refusals). */
bool PlanProbes(const TSharedPtr<FJsonObject>& Payload, const FField& Field, FProbeTest& Test, FString& Why, FString& Code);

/** With keepPlayTest the probe Blueprint written and saved. False with Why, Code. */
bool WriteProbes(UEngineWireSubsystem& Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, FProbeTest& Test, FString& Why, FString& Code);

/** With keepPlayTest the probes placed (a level edit, inside the compile's one undo step), their rows in Report (probes,
 *  probeFlakesPerTick) and the Play test's facts in Test. False with Why, Code (SPAWN_FAILED). */
bool PlaceProbes(const TSharedPtr<FJsonObject>& Payload, UWorld& World, const FPrecip& Precip, const FSampling& Sampling, const FField& Field, FProbeTest& Test,
                 FJsonObject& Report, FString& Why, FString& Code);
} // namespace McpWeather
