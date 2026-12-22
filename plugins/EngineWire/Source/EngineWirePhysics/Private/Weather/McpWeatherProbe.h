// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "McpPhysicsDirector.h"
#include "Misc/Optional.h"
#include "Weather/McpWeather.h"

class AActor;
class UBlueprint;

// The weather probe (McpWeatherProbe.cpp): an Actor Blueprint of plain engine nodes placed on a surface patch (its
// location the patch's middle, its up the surface normal, the patch HalfCm either way along its forward and right).
// Each tick it drops ProbeFlakes flakes as the precipitation falls: a direction drawn uniformly (in solid angle) from
// the flutter cone, a point drawn uniformly on the patch, the flake started on the sky plane above that point and
// traced down to it by the running game's own collision, then back up from where it landed to where it started, as
// the compile traces it; ProbeLanded counts those that reach their point (within LandCm) and trace back clear,
// ProbeFraction is landed over launched. compile_weather_surfaces with keepPlayTest places probes on covered and
// exposed sites and keeps a Play test: a covered patch never gets a flake, an exposed one gets the share the compile
// predicts. A probe's flakes start on the same sky plane the compile's particles fall from (above every level's
// blocking geometry but the actors the call left out of the sky test and the sky domes, which the running game still
// has: an exposed patch whose flights would meet one, as near the rim of a round dome, gets no probe), so the Play test
// judges the same shelter. The probes of a compile are labelled <probePrefix>_<n> and planned as
// McpPhysicsDirector::PlanDirector plans a director (McpWeatherProbeOwn.cpp): each probe set's flake count is its
// Blueprint's class default, so by default the prefix's probes keep the Blueprint they run when it serves them alone,
// else get one of their own (/Game/Weather/<level>/BP_<probePrefix>, then _2, _3...), and a Blueprint that serves any
// other actor is refused (BLUEPRINT_IN_USE); a probe running another Blueprint is replaced, and a label another actor
// answers to is refused (ACTOR_NAME_TAKEN).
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

/** The half side of the probe patch on Site: from the site's own size, 3 to 10 cm. */
inline double ProbeHalfCm(const FSite& Site) { return FMath::Clamp(0.3 * FMath::Sqrt(Site.Area), 3.0, 10.0); }

/** Whether the probe patch on Site lies wholly on Site's own surface: the points its flakes are aimed at, checked half
 *  a cell apart over the whole patch with its corners and edges, have that surface straight below or above them, along
 *  the normal, within LandCm (a patch at a mesh's edge hangs past it, and the flakes aimed past the edge would count as
 *  stopped). */
bool PatchOnSurface(const UWorld& World, const FField& Field, const FSite& Site, int32 Channel);

/** Whether no flake falling onto the probe patch on Site from the sky plane meets one of the actors the sky test passes
 *  through (Field.SkyIgnore) on its way down or traced back up. The running game still has them, so where one does, a
 *  probe would count a shelter that the weather laid there does not have. */
bool FlightsClear(const FPrecip& Precip, const FField& Field, const FSite& Site, int32 Channel);

/** The share of flakes aimed at Probe's patch that land on their point, by the same flight the probe flies. */
void PredictProbe(const UWorld& World, const FPrecip& Precip, double SkyZ, int32 Channel, FProbe& Probe);

/** The probe's recipe for McpBlueprintBehaviour::Author. */
TSharedPtr<FJsonObject> ProbeRecipe(int32 Flakes);

/** n when Label is exactly <Prefix>_<n> (n decimal digits; the prefix in any case, as labels are found), else -1: so
 *  "RoofProbe_3" is no probe of the prefix "Probe". */
int32 ProbeIndex(const FString& Label, const FString& Prefix);

/** Whether Actor is a weather probe, whatever Blueprint it runs: its class holds the probe's variables. */
bool IsProbe(const AActor& Actor);

/** compile_weather_surfaces's keepPlayTest, from the sites chosen to the Play test's facts. */
struct FProbeTest
{
    bool bKeep = false;
    TArray<int32> Chosen; // the sites the probes go on
    int32 Flakes = 100;
    double Hold = 6.0;
    FString Prefix;       // the probes' labels, <Prefix>_<n>
    FString Path;
    UBlueprint* Blueprint = nullptr;
    /** Each probe's place, as PlanDirector plans a director's: the probe there reused, or replaced, or a new one. */
    TArray<McpPhysicsDirector::FDirectorPlan> Places;
    /** The probe Blueprint's recipe before this compile wrote it, put back when a later step of the compile fails. */
    TOptional<McpPhysicsDirector::FRecipeBefore> Before;
    TArray<FString> Facts;
};

/** Before anything is written: with keepPlayTest the probe sites, chosen on covered and exposed sites whose patch lies
 *  wholly on their surface (traced on Sampling's channel), the exposed ones with FlightsClear, then PlanProbePlaces.
 *  False with Why, Code (PATH_NOT_PERMITTED: geometry in a level the caller may not see sets the sky plane, whose height
 *  every probe would hold; NO_PROBES; and PlanProbePlaces's). */
bool PlanProbes(const TSharedPtr<FJsonObject>& Payload, UWorld& World, const FPrecip& Precip, const FSampling& Sampling, const FField& Field, FProbeTest& Test,
                FString& Why, FString& Code);

/** The probes' labels, Blueprint and places (McpWeatherProbeOwn.cpp), by PlanDirector's rules for a set of probes that
 *  share one Blueprint: Given (probeBlueprintPath), else the one the prefix's probes run when it serves them alone, else
 *  the first free /Game/Weather/<level>/BP_<Prefix>[_N]; an existing one claimed for the prefix's probes the caller may
 *  see; a placed probe running another Blueprint replaced in its own level, a new one placed in the current level.
 *  False with Why, Code: ACTOR_NAME_TAKEN (a label is another actor's, or a probe's the caller may not see),
 *  BLUEPRINT_IN_USE, NOT_AN_ACTOR_BLUEPRINT, PATH_NOT_PERMITTED (also the level a probe would go in), the path's refusals. */
bool PlanProbePlaces(UWorld& World, const FString& Given, FProbeTest& Test, FString& Why, FString& Code);

/** With keepPlayTest the probe Blueprint written and saved (its package added to Saved), its recipe before held in
 *  Test.Before; one written but not saved is put back. False with Why, Code. */
bool WriteProbes(UEngineWireSubsystem& Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, FProbeTest& Test, TArray<FString>& Saved,
                 FString& Why, FString& Code);

/** With keepPlayTest the probes placed as Test.Places says (McpPhysicsDirector::PlaceDirector) and this prefix's probes
 *  past them removed, whatever Blueprint they run (level edits, inside the compile's one undo step), their rows in
 *  Report (probes, probeBlueprint, probeFlakesPerTick) and the Play test's facts in Test. False with Why, Code
 *  (SPAWN_FAILED). */
bool PlaceProbes(UWorld& World, const FPrecip& Precip, const FSampling& Sampling, const FField& Field, FProbeTest& Test, FJsonObject& Report, FString& Why,
                 FString& Code);
} // namespace McpWeather
