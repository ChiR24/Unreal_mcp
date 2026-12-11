// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

class FMcpBridgeWebSocket;
class UEngineWireSubsystem;
class UMaterialInstanceConstant;
class UStaticMeshComponent;
class UTexture2D;
class UWorld;

// Weather on surfaces (animation_physics compile_weather_surfaces, audit_weather_surfaces): snow and wetness laid on a
// level's static meshes by how much of the falling precipitation reaches each part of them, after Fearing, "Computer
// Modelling of Fallen Snow" (SIGGRAPH 2000). Each surface is cut into launch sites, finer where exposure changes; from
// each, particles are sent up against the fall through the flakes' flutter cone (tilted by the wind) and the share
// that reaches the sky is its exposure, so a covered site gets none (McpWeatherSky.cpp, McpWeatherSites.cpp). Snow is
// the precipitation's water equivalent caught there, at the snow's density; snow on a slope past its angle of repose
// slides to the site below it, or falls off an edge onto what lies under it, and neighbouring snow surfaces steeper
// than that angle level out (McpWeatherSnow.cpp). Wetness is a water film filled by the rain caught and emptied by
// drying. The result is baked into a texture per mesh over its lightmap UVs, or UV 0 (R snow, G wetness; McpWeatherBake.cpp) and
// shown by an overlay material reading it (McpWeatherLook.cpp), and a kept Play test drops random flakes in the running game onto probe patches (McpWeatherProbe.cpp).
namespace McpWeather
{
inline constexpr double SkyMarginCm = 100.0; // the sky plane above the highest surface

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
    double Spacing = 50.0;      // the base site side used (raised to stay within MaxSites)
    double FallenCm3 = 0.0;     // snow volume laid before stability
    double SlidCm3 = 0.0;       // moved by stability
    double LostCm3 = 0.0;       // fell off onto nothing sampled
    int32 Traces = 0;
};

/** The precipitation and the sampling a call asks for (McpWeatherSky.cpp). */
FPrecip PrecipOf(const TSharedPtr<FJsonObject>& Payload);
FSampling SamplingOf(const TSharedPtr<FJsonObject>& Payload);

/** Unit fall directions filling the cone about the sky direction (minus Fall), uniform in solid angle. */
TArray<FVector> SkyDirections(const FPrecip& Precip, int32 Count);

/** The share of Dirs that reach SkyZ from Pos (offset along Normal), and the water caught per gauge unit. */
void ExposureAt(const UWorld& World, const FVector& Pos, const FVector& Normal, const TArray<FVector>& Dirs, double SkyZ, int32 Channel,
                const TArray<const AActor*>& Ignore, double& OutExposure, double& OutCatch);

/** The launch sites of Components, refined where exposure changes, each with its exposure. False with Why. */
bool BuildSites(UWorld& World, const FPrecip& Precip, const FSampling& Sampling, FField& Field, FString& Why);

/** Snow (with stability) or wetness on every site. */
void Accumulate(UWorld& World, const FPrecip& Precip, const FSampling& Sampling, FField& Field);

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

/** Each component's weather map, saved under Folder (McpWeatherBake.cpp). False with Why. */
bool Bake(const FField& Field, const FPrecip& Precip, double DepthScaleCm, const FString& Folder, TArray<FBaked>& Out, FString& Why);

/** The weather's look (McpWeatherLook.cpp): the overlay material made once per UV channel through EngineWire's own
 *  material tools and an instance of it per mesh with its map (each Baked's Look), all saved; a Row per mesh. Nothing
 *  in the level changes. False with Why, Code. */
bool ApplyLook(UEngineWireSubsystem& Bridge, const FString& RequestId, TArray<FBaked>& Baked, double DepthScaleCm, const FString& Folder,
               TArray<TSharedPtr<FJsonValue>>& Rows, FString& Why, FString& Code);

/** Each mesh's Look set as its overlay material (5.1+), and each Row's overlay saying whether it is: a level edit, made
 *  inside the compile's one undo step. */
void ShowLooks(const TArray<FBaked>& Baked, const TArray<TSharedPtr<FJsonValue>>& Rows);

/** The handlers. */
bool HandleCompileWeather(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleAuditWeather(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpWeather
