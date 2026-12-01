// Copyright (c) 2025 EngineWire Contributors
// Volumetric lighting (build_environment compile_volumetric_lighting, audit_volumetric_lighting): the air of a level
// made a physical medium, its light shafts measured, and its many lights kept within a shadow budget. The height
// fog's volumetric medium is set from what an observer would measure: the meteorological visibility (Koschmieder: the
// distance at which a black target fades to 2% contrast, V = 3.912 / extinction), the scattering anisotropy of its
// particles (Henyey-Greenstein g), their albedo and the height over which the medium halves. The key light's share
// of the frame scattered in the air (rendered with and without its volumetric scattering) is solved to the asked
// share. Each surface point in view is lit by the shadowed local lights whose reach covers it; where more than the
// budget overlap, MegaLights takes them when the renderer can (hardware ray tracing), else the shadows the frame
// needs least (their light on the points they cover, against the points over budget they relieve) are turned off,
// greedily, until no point is over. Lumen is made the volume's global illumination and reflections.
#pragma once

#include "CoreMinimal.h"

class FJsonObject;
class UWorld;
class AActor;
class AExponentialHeightFog;
class ALight;
class APostProcessVolume;

namespace McpVolumetricLighting {
struct FMedium {
  FString Name;
  double Visibility = 2000;   // meteorological visibility, m
  double Anisotropy = 0.75;   // Henyey-Greenstein g: 0 even, towards 1 forward (shafts towards the light)
  FLinearColor Albedo = FLinearColor::White;
  double HalfHeight = 100;    // m over which the density halves
  double Shafts = 0.15;       // the key's in-scattered share of the frame's light
};
bool FindMedium(const FString &Name, FMedium &Out);
TArray<FString> MediumNames();
// Height fog parameters for a medium: FogDensity (at the fog's height) and FogHeightFalloff, as the engine reads them
// (a density of D is an extinction of 0.05 D per metre in the volumetric fog at scale 1).
double FogDensityFor(double VisibilityMetres, double ExtinctionScale);
double VisibilityFor(double FogDensity, double ExtinctionScale);
double FalloffFor(double HalfHeightMetres);

struct FSpec {
  FMedium Medium;
  FString KeyName;      // the key light (default the atmosphere sun, else the brightest directional light)
  int32 ShadowBudget = 4; // shadowed local lights over any surface point
  FString MegaLights = TEXT("auto"); // auto: when over budget and the renderer can; on; off
  bool bLumen = true;
  bool bSolveShafts = true;
};
bool ReadSpec(const TSharedPtr<FJsonObject> &Payload, FSpec &Out, FString &OutWhy);

// The surface points of the view, from its depth.
struct FPoints {
  TArray<FVector> At;
  int32 Pixels = 0;
};
// A local light's reach and weight.
struct FLocal {
  ALight *Light = nullptr;
  bool bShadowed = false;
  double Weight = 0; // its light on the points it reaches, summed
  TArray<int32> Covers;
};
struct FOverlap {
  TArray<FLocal> Lights;
  TArray<int32> Count; // shadowed lights over each point
  int32 Max = 0, Over = 0; // the most over one point; points over budget
};
FPoints SurfacePoints(UWorld &World, const FVector &At, const FRotator &Turn, float Fov, const FIntPoint &Size);
FOverlap Overlap(UWorld &World, const FPoints &Points, int32 Budget);
// Lights whose shadows are turned off, greedily, until no point is over Budget (Overlap is brought up to date).
TArray<ALight *> CullShadows(FOverlap &Overlap, int32 Budget);
bool CanMegaLights();
bool MegaLightsOn(const APostProcessVolume *Post);
bool SetMegaLights(APostProcessVolume &Post, bool bOn);

// The key's in-scattered share of the frame: (with - without) / with, mean HDR luminance.
double ShaftShare(UWorld &World, ALight &Key, const FVector &At, const FRotator &Turn, float Fov);

ALight *FindKey(UWorld &World, const FString &Name);
AExponentialHeightFog *FindFog(UWorld &World);
APostProcessVolume *FindPost(UWorld &World); // the first unbound volume
// Whether the view's global illumination and reflections resolve to Lumen (the volume's override, else the project's).
bool LumenOn(const APostProcessVolume *Post, FString &OutWhy);
inline const TCHAR *const Tag = TEXT("MCP_VolumetricLighting");
void WriteTargets(AExponentialHeightFog &Fog, const FSpec &Spec);
bool ReadTargets(const AExponentialHeightFog &Fog, FSpec &Out);

// The look the air is kept as by default (keepLook, E10): Volumetric_<medium>.
inline FString LookName(const FMedium &Medium) { return TEXT("Volumetric_") + Medium.Name; }
TSharedPtr<FJsonObject> Audit(UWorld &World, const TSharedPtr<FJsonObject> &Payload, FString &OutWhy, FString &OutCode);
} // namespace McpVolumetricLighting

class UEngineWireSubsystem;
class FMcpBridgeWebSocket;
namespace McpLightingHandlers {
bool HandleVolumetricLighting(UEngineWireSubsystem &Bridge, const FString &RequestId, const TSharedPtr<FJsonObject> &Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
}
