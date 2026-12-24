// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

class AActor;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;
namespace McpPhysicsLatent { struct FDeadline; }
class UMaterialInstanceConstant;
class UStaticMeshComponent;
class UTexture2D;
class UWorld;

// Weather on surfaces (animation_physics compile_weather_surfaces, audit_weather_surfaces): snow and wetness laid on a
// level's static meshes by how much of the falling precipitation reaches each part of them, after Fearing, "Computer
// Modelling of Fallen Snow" (SIGGRAPH 2000). Each surface is cut into launch sites, finer where exposure changes; for
// each, particles fall onto it from the sky plane along the flakes' flutter cone (tilted by the wind) and the share
// that reaches it is its exposure, so a covered site gets none (McpWeatherSky.cpp, McpWeatherSites.cpp). Each flake's
// path is traced both ways, down from the sky plane as it falls and back up from the site, and it reaches the site only
// when neither trace meets anything: a one-sided mesh meets a trace only on its face, so a roof facing up stops it on
// the way down and a ceiling facing down (an interior kit's or a blockout's, with no roof over it) on the way up, as a
// solid stops it either way. The sky's own boundary is no shelter: a sky dome (SkyDomes: an actor around all the rest,
// above it, met from below over it and not from above) is passed through and the sky plane lies inside it, above
// every loaded level's other geometry that blocks the traces, whether it is laid or not, but the actors the call
// leaves out (skyIgnore): the surfaces gathered only say where the weather is laid, and a bridge, tree or roof over
// them shelters them all the same. The reply names what covers the sites and the sky domes passed through
// (McpWeatherShelter.cpp). Snow is the precipitation's water equivalent caught there, at the snow's density; snow on a
// slope past its angle of repose slides to the site below it, or falls off an edge onto what lies under it, and
// neighbouring snow surfaces steeper than that angle level out (McpWeatherSnow.cpp). Wetness is a water film filled by
// the rain caught and emptied by drying. The result is baked into a texture per mesh over its lightmap UVs, or UV 0
// (R snow, G wetness; McpWeatherBake.cpp) and shown by an overlay material reading it (McpWeatherLook.cpp), and a kept
// Play test drops random flakes in the running game onto probe patches, each traced the same two ways
// (McpWeatherProbe.cpp).
namespace McpWeather
{
inline constexpr double SkyMarginCm = 100.0; // the sky plane above the highest geometry that blocks the traces
inline constexpr double SiteLiftCm = 0.5;    // a flake's aim: this far off the site along its normal, clear of its own triangles

/** Where a flake falling onto From along Dir (pointing up, to the sky) starts: on the sky plane SkyZ. */
inline FVector SkyStart(const FVector& From, const FVector& Dir, double SkyZ) { return From + Dir * (FMath::Max(0.0, SkyZ - From.Z) / Dir.Z); }

/** The precipitation: what falls, from where, how hard and for how long. */
struct FPrecip
{
    bool bSnow = true;
    FVector Fall = FVector(0.0, 0.0, -1.0); // unit direction of fall, wind included
    double ConeDeg = 15.0;                  // flutter: half-angle of the cone the fall directions fill
    double RateMmH = 2.0;                   // water equivalent a level open gauge catches, mm per hour
    double Hours = 2.0;
    double SnowDensity = 100.0;             // kg/m^3 (fresh snow about 50 to 150)
    double ReposeDeg = 50.0;                // snow's angle of repose
    double FilmMm = 0.5;                    // the water film a surface holds when fully wet, mm
    double DryingMmH = 0.2;                 // evaporation, mm per hour
};

/** How finely surfaces are cut and sampled. */
struct FSampling
{
    double SiteCm = 50.0;    // the largest launch site's side
    double MinSiteCm = 6.0;  // refinement stops here
    int32 Rays = 192;        // particles per sample
    double Refine = 0.2;     // a site is cut where its samples' exposures differ by more than this
    int32 MaxSites = 40000;
    int32 Channel = 0;       // ECollisionChannel traced (ECC_Visibility by default)
    double BudgetSeconds = 300.0; // the whole analysis's time: the sky test's traces, refinement and the snow's settling
};

/** One launch site: a piece of one component's surface. */
struct FSite
{
    FVector Pos = FVector::ZeroVector, Normal = FVector::UpVector;
    double Area = 0.0;      // cm^2
    double Exposure = 0.0;  // share of the cone's particles that reach the sky
    double Catch = 0.0;     // water caught per unit area, per unit an open level gauge catches
    double SnowCm = 0.0;    // after stability
    double Wetness = 0.0;   // 0..1
    int32 Component = -1;
};

/** Sites by a spatial hash of cell Radius: those within Radius of a point (Filter: which sites it holds). */
struct FGrid
{
    const TArray<FSite>& Sites;
    double Radius;
    TMap<FIntVector, TArray<int32>> Cells;

    FGrid(const TArray<FSite>& InSites, double InRadius, int32 OnlyComponent = -1) : Sites(InSites), Radius(InRadius)
    {
        for (int32 I = 0; I < Sites.Num(); ++I)
        {
            if (OnlyComponent < 0 || Sites[I].Component == OnlyComponent)
            {
                Cells.FindOrAdd(CellOf(Sites[I].Pos)).Add(I);
            }
        }
    }
    FIntVector CellOf(const FVector& P) const { return FIntVector(FMath::FloorToInt(P.X / Radius), FMath::FloorToInt(P.Y / Radius), FMath::FloorToInt(P.Z / Radius)); }
    void Near(const FVector& P, TFunctionRef<void(int32)> Each) const
    {
        const FIntVector C = CellOf(P);
        for (int32 X = -1; X <= 1; ++X)
            for (int32 Y = -1; Y <= 1; ++Y)
                for (int32 Z = -1; Z <= 1; ++Z)
                {
                    if (const TArray<int32>* In = Cells.Find(C + FIntVector(X, Y, Z)))
                    {
                        for (const int32 J : *In)
                        {
                            if (FVector::DistSquared(P, Sites[J].Pos) <= Radius * Radius)
                            {
                                Each(J);
                            }
                        }
                    }
                }
    }
};


/** The surfaces, their sites, and the totals. */
struct FField
{
    TArray<UStaticMeshComponent*> Components;
    TArray<FSite> Sites;
    double SkyZ = 0.0;
    const AActor* SkyBy = nullptr;    // the actor whose geometry sets SkyZ; null when the laid surfaces' own top does
    TArray<const AActor*> SkyIgnore;  // the actors the sky test passes through: skyIgnore's and the sky domes
    TArray<const AActor*> SkyDomes;   // the sky domes found (SkyDomes), outermost first
    double Spacing = 50.0;      // the base site side used (raised to stay within MaxSites)
    double FallenCm3 = 0.0;     // snow volume laid before stability
    double SlidCm3 = 0.0;       // moved by stability
    double LostCm3 = 0.0;       // fell off onto nothing sampled
    bool bSettled = true;       // the snow lies at its angle of repose; false when the sweeps ended with it still moving
    int64 Traces = 0;
    const TCHAR* Refinement = TEXT("complete"); // or what stopped it: maxSites (the site budget), budgetSeconds (the time)
};

/** The precipitation and the sampling a call asks for (McpWeatherSky.cpp). */
FPrecip PrecipOf(const TSharedPtr<FJsonObject>& Payload);
FSampling SamplingOf(const TSharedPtr<FJsonObject>& Payload);

/** Unit fall directions filling the cone about the sky direction (minus Fall), uniform in solid angle. */
TArray<FVector> SkyDirections(const FPrecip& Precip, int32 Count);

/** Whether a trace from Start to End meets Actor's own collision, as the sky test's traces would (Channel, complex, so a
 *  one-sided mesh only on its face), and where first: OutTime its share of the way from Start to End. */
bool Meets(const AActor& Actor, int32 Channel, const FVector& Start, const FVector& End, double* OutTime = nullptr);

/** The sky domes, outermost first: actors around the rest of every loaded level's registered geometry that blocks
 *  traces on Channel (Ignore's actors and the domes outside left out). A dome's footprint holds all the others', its
 *  top rises above theirs, over their middle a trace up meets its collision more than SkyMarginCm above them (the sky
 *  plane lies inside it) while the same trace down does not, and level traces from halfway up that gap meet it on every
 *  side: the inside of a one-sided sky sphere or sky box. Never a solid lid or one with double-sided collision, which a
 *  trace meets from above too, nor a plane or ceiling facing down over the rest, which no level trace from under it
 *  meets. */
TArray<const AActor*> SkyDomes(const UWorld& World, int32 Channel, const TArray<const AActor*>& Ignore);

/** The sky plane: SkyMarginCm above the highest of Top and every loaded level's registered geometry that blocks traces
 *  on Channel, whoever's level it lies in (a sky test meets all of it), but Ignore's actors (skyIgnore's and the sky
 *  domes, so the plane lies inside them). OutBy is the actor whose geometry is highest, when it reaches Top (null when
 *  Top stands). */
double SkyTop(const UWorld& World, int32 Channel, double Top, const TArray<const AActor*>& Ignore, const AActor*& OutBy);

/** The share of Dirs whose flake, falling from SkyZ, reaches Pos (offset along Normal) with nothing but Ignore's actors
 *  in its way, traced down from the sky plane and back up from Pos, and the water caught per gauge unit. Returns the
 *  traces run. */
int32 ExposureAt(const UWorld& World, const FVector& Pos, const FVector& Normal, const TArray<FVector>& Dirs, double SkyZ, int32 Channel,
                 const TArray<const AActor*>& Ignore, double& OutExposure, double& OutCatch);

/** What covers the laid surfaces, into Out (McpWeatherShelter.cpp): skyZ and skySetBy (the actor whose geometry sets
 *  the sky plane), only when that actor is in a level the caller may see; skyDomes, the sky domes passed through that
 *  the caller may see; and shelter: over each fully covered upward site, the first thing a flake falling onto it meets
 *  on its way down, or else on the way back up (a ceiling), its area summed by actor, largest first; actors in levels
 *  the caller may not see are counted in one row (outsidePaths), never named or placed. */
void ReportShelter(const UWorld& World, const FPrecip& Precip, const FSampling& Sampling, const FField& Field, FJsonObject& Out);

/** The base cut's depth for a triangle whose longest side is Longest: it is cut into four (each side halved) until no
 *  side is longer than SiteCm, so it makes 4^depth pieces (McpWeatherSites.cpp). At most MaxBaseDepth. */
inline constexpr int32 MaxBaseDepth = 16;
int32 BaseDepth(double Longest, double SiteCm);

/** The base site size: the first of Spacing, 1.5 Spacing, 2.25 Spacing... at which the base cut of triangles with these
 *  longest sides makes at most MaxSites pieces (one where Faces is false: no fall direction reaches it, so it stays
 *  whole), counted before any piece is made. OutPieces is that count. Each triangle whole must fit in MaxSites. */
double BaseSpacing(const TArray<double>& Longest, const TArray<bool>& Faces, double Spacing, int32 MaxSites, int64& OutPieces);

/** The launch sites of Components, refined where exposure changes, each with its exposure, within Deadline. False with
 *  Why and Code (NO_SURFACES, INVALID_ARGUMENT, WEATHER_TIMEOUT: the sky test could not reach every site in time). */
bool BuildSites(UWorld& World, const FPrecip& Precip, const FSampling& Sampling, const McpPhysicsLatent::FDeadline& Deadline, FField& Field,
                FString& Why, FString& Code);

/** Snow (with stability) or wetness on every site. False with Why (code WEATHER_TIMEOUT) when the snow's paths between sites
 *  could not be traced, or it could not settle, within Deadline. */
bool Accumulate(UWorld& World, const FPrecip& Precip, const FSampling& Sampling, const McpPhysicsLatent::FDeadline& Deadline, FField& Field, FString& Why);

/** The weather over Payload's surfaces (the actors named, or every static mesh of the level the caller may see) laid
 *  into Field, the sky test passing through skyIgnore's actors, and the report of it (McpWeatherLay.cpp). Null with
 *  Why, Code on a refusal (ACTOR_NOT_FOUND: an actor named in actorNames or skyIgnore). */
TSharedPtr<FJsonObject> Lay(UWorld& World, const TSharedPtr<FJsonObject>& Payload, const FPrecip& Precip, const FSampling& Sampling, FField& Field,
                            FString& Why, FString& Code);

/** The name a mesh's weather map and look are kept under (McpWeatherTargets.cpp): its actor's label and its component's
 *  name, read by people, and a hash of the component's full path, so two meshes never share them (two copies of a prop
 *  keep one label; "Wall 1" and "Wall_1" make one name). */
FString AssetKey(const FString& Label, const FString& Component, const FString& PathName);
FString AssetKey(const UStaticMeshComponent& Mesh);

/** The asset names a compile writes in its folder: a mesh's map (T_Weather_<key>) and look (MI_Weather_<key>), a UV
 *  channel's overlay material, and the empty map that material compiles against. */
FString MapName(const UStaticMeshComponent& Mesh);
FString LookName(const UStaticMeshComponent& Mesh);
FString LookMaterialName(int32 Channel);
inline const TCHAR* const EmptyMapName = TEXT("T_EngineWireWeather_None");

/** The UV channel a mesh's map lies over: its lightmap channel, or 0 when it has none of its own. -1 without render data. */
int32 MapChannel(const UStaticMeshComponent& Mesh);

/** Before the first write: whether every asset a compile writes under Folder may be written there (each mesh's map
 *  T_Weather_<key> and look MI_Weather_<key>, each UV channel's overlay material and its empty map): an asset of that
 *  kind already there, rewritten, or room for a new one. False with Why and Code (PATH_NOT_PERMITTED, ENGINE_CONTENT,
 *  INVALID_PATH, ASSET_ALREADY_EXISTS: another kind of asset holds the name). */
bool CheckWrites(const FField& Field, const FString& Folder, FString& Why, FString& Code);

/** One mesh's weather map: a texture over its lightmap UVs, or UV 0 (R snow depth over DepthScaleCm, G wetness). */
struct FBaked
{
    UStaticMeshComponent* Mesh = nullptr;
    UTexture2D* Map = nullptr;
    UMaterialInstanceConstant* Look = nullptr; // the instance showing it (ApplyLook)
    int32 Channel = 0;  // the UV channel it covers
    int32 Size = 0;
    double Most = 0.0;  // the largest snow depth (cm) or wetness on it
    bool bSnow = true;
};

/** Each component's weather map, saved under Folder (McpWeatherBake.cpp), each saved one's package added to Saved.
 *  False with Why and Code. */
bool Bake(const FField& Field, const FPrecip& Precip, double DepthScaleCm, const FString& Folder, TArray<FBaked>& Out, TArray<FString>& Saved,
          FString& Why, FString& Code);

/** The weather's look (McpWeatherLook.cpp): the overlay material made once per UV channel through EngineWire's own
 *  material tools and an instance of it per mesh with its map (each Baked's Look), all saved (each package added to
 *  Saved); a Row per mesh. Nothing in the level changes. False with Why, Code. */
bool ApplyLook(UEngineWireSubsystem& Bridge, const FString& RequestId, TArray<FBaked>& Baked, double DepthScaleCm, const FString& Folder,
               TArray<TSharedPtr<FJsonValue>>& Rows, TArray<FString>& Saved, FString& Why, FString& Code);

/** Each mesh's Look set as its overlay material (5.1+), and each Row's overlay saying whether it is, and
 *  replacedOverlay the overlay material it had before when that was another: a level edit, made inside the compile's
 *  one undo step. */
void ShowLooks(const TArray<FBaked>& Baked, const TArray<TSharedPtr<FJsonValue>>& Rows);

/** After the compile's undo step was taken back: each Row's overlay says whether its mesh shows the Look now (it does
 *  only when it did before the compile), and replacedOverlay is dropped, since nothing stays replaced. */
void LooksTakenBack(const TArray<FBaked>& Baked, const TArray<TSharedPtr<FJsonValue>>& Rows);

/** The handlers. */
bool HandleCompileWeather(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleAuditWeather(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpWeather
