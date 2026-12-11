// Copyright (c) 2025 EngineWire Contributors
// Glass and its caustics (build_environment compile_glass, audit_glass), from the optics of McpGlassOptics.h.
//  - The glass: a mesh actor given a thin-translucent instance whose refraction is the glass's index at 532 nm, whose
//    specular is its normal-incidence reflectance (F0 / 0.08, the engine's specular scale), whose transmittance colour
//    is Beer-Lambert's over the mesh's mean chord (4 V / S, Cauchy's formula for a convex body), and whose shadow is
//    cast as masked: the sun does not pass through the glass in the engine, all light through it comes as caustics.
//  - The caustics: photons from the level's sun over the glass's silhouette, each direction drawn over the sun's disc
//    (its light source angle), each stopped by whatever in the level's collision stands between the sun and the glass
//    (the glass's shade), each traced per channel at that channel's index through the glass (McpGlassOptics::Walk)
//    and from where it leaves through the level's collision to the surface it lands on. Landing points are projected
//    along the sun onto a plane across it; their density there (k nearest neighbours) over the sun's irradiance is the
//    share of the sun each point of that plane receives through the glass. That share, along the sun's direction, is
//    exactly the irradiance ratio on any Lambertian surface it lands on, whatever the surface's slope, so three
//    directional lights (red, green and blue, each the sun's channel through the atmosphere) on lighting channel 1 carry
//    it: each a light function sampling its channel of the caustic texture, each cast shadowed. A light shadows and
//    lights only primitives whose lighting channels meet its own (the renderer's AffectsPrimitive), so: the glass is on
//    channel 0 alone, and neither receives nor shadows the caustics; what shades the glass is taken off channel 1, as its
//    shade is in the trace already (on channel 1 it would shadow the light through the glass a second time, wherever that
//    light lands in its shadow); every other surface photons land on is put on channels 0 and 1. A projector along the
//    sun draws a photon where it landed only when the landing faces the sun and is the first surface along the sun past
//    the glass and its shade: a photon landing anywhere else (light reflected back onto the faces turned from the sun,
//    onto what shades the glass, or under something else) is left out of the texture and reported (Undrawn). Specular
//    from the caustic lights is off: light that came through glass arrives from the glass, not the sun, so only its
//    irradiance (what a diffuse surface shows) is exact.
#pragma once

#include "CoreMinimal.h"
#include "CollisionQueryParams.h"
#include "Domains/Glass/McpGlassOptics.h"

class AActor;
class ADirectionalLight;
class UEngineWireSubsystem;
class FMcpBridgeWebSocket;
class FJsonObject;
class FJsonValue;
class UMaterial;
class UMaterialInstanceConstant;
class UObject;
class UPrimitiveComponent;
class UTexture2D;
class UWorld;

namespace McpGlass {
inline const TCHAR *const Folder = TEXT("/Game/EngineWire/Glass");
inline const TCHAR *const CausticTag = TEXT("MCP_GlassCaustic");

struct FSpec {
  FString Actor, Name, Glass = TEXT("bk7"); // Name: the request's name, else the glass's label (GlassName)
  FLinearColor Tint = FLinearColor::White; // transmittance through ThicknessCm
  double ThicknessCm = 1;
  int32 Photons = 400000, Texels = 256, Neighbours = 24;
};
bool ReadSpec(const TSharedPtr<FJsonObject> &Payload, FSpec &Out, FString &OutWhy);

// The sun the caustics come from: the level's atmosphere sun, or its brightest directional light.
struct FSun {
  ADirectionalLight *Light = nullptr;
  FVector3d Dir;              // the way its light travels
  double HalfAngle = 0;       // radians, half its light source angle
  FLinearColor Irradiance;    // lux per channel arriving on a plane across it (colour, intensity, atmosphere)
};
bool FindSun(UWorld &World, FSun &Out, FString &OutWhy);

// The glass's triangles in world space, cm, wound outward (by the sign of the enclosed volume); its volume and area.
bool GlassTriangles(AActor &Actor, McpGlassOptics::FTriangles &Out, double &OutVolume, double &OutArea, FString &OutWhy);

// The traced caustic: per channel, the share of the sun on a W x H grid over the plane (origin, U, V across the sun),
// normalised to its maximum (Max).
struct FCaustic {
  FVector3d Origin, U, V;
  double U0 = 0, V0 = 0, Size = 0; // the grid covers [U0, U0 + Size] x [V0, V0 + Size]
  int32 Texels = 0;
  TArray<FLinearColor> Share; // Texels^2, each channel over its Max
  FVector3d Max = FVector3d::ZeroVector;
  FVector3d Transmitted = FVector3d::ZeroVector; // flux landed over flux onto the glass, per channel
  FVector3d Outside = FVector3d::ZeroVector;     // of that, landed beyond the grid (left out of the texture)
  FVector3d Undrawn = FVector3d::ZeroVector;     // of that, landed where the lights along the sun cannot put it (left out)
  FVector3d Index = FVector3d::ZeroVector;
  double MeanChordCm = 0; // 4 V / S: the mean path through the glass of light crossing it from every direction
  int32 Emitted = 0, OnGlass = 0, Landed = 0, Lost = 0;
  // Photons whose line meets the glass but that something in the level stops before it: the glass's shade, by what casts
  // it (actor label, photons stopped), most first. OnGlass counts only the photons that reach the glass.
  int32 Shaded = 0;
  TArray<TPair<FString, int32>> ShadedBy;
  TArray<TWeakObjectPtr<AActor>> ShadeActors; // the actors ShadedBy names, in its order
  TArray<TWeakObjectPtr<UPrimitiveComponent>> Receivers;
  double Seconds = 0;
};
// What first stops the sun on the way from At towards it (ToSun, unit): a visible primitive that casts shadows, as the
// engine's sun is stopped, found through the level's collision with Query's ignored actors left out; null when the sun
// is seen. With bCausticChannel only a primitive on lighting channel 1 stops it, as only those shadow the caustic lights.
const UPrimitiveComponent *SunBlocker(UWorld &World, const FVector3d &At, const FVector3d &ToSun, FCollisionQueryParams Query, bool bCausticChannel = false);
// What shades the glass now: the actors that stop the sun on its way to the glass along a Grid x Grid scan of the
// glass's silhouette across the sun's centre, each with the share of the glass's silhouette it shades, most first.
TArray<TPair<AActor *, double>> ShadeOf(UWorld &World, AActor &Glass, const McpGlassOptics::FBvh &Bvh, const FSun &Sun, int32 Grid = 64);
// False with OutWhy when no photon reaches the glass: none meets it, or the sun is stopped before it everywhere (Shaded).
bool Trace(UWorld &World, AActor &Glass, const FSun &Sun, const FSpec &Spec, FCaustic &Out, FString &OutWhy);
// The share of the sun at world point P, per channel (not normalised); zero outside the grid.
FVector3d ShareAt(const FCaustic &C, const FVector3d &P);

// Materials: the shared glass and light-function parents (made or brought up to date), the kept instances and texture.
// AssetPackages: every package compile_glass of Name may change, the shared parents and their texture included.
TArray<FString> AssetPackages(const FString &Name);
UMaterial *GlassParent(FString &OutWhy);
UMaterial *CausticParent(FString &OutWhy);
UMaterialInstanceConstant *Instance(const FString &AssetName, UMaterial &Parent, FString &OutWhy);
// The texture written in memory; the caller saves it.
UTexture2D *WriteTexture(const FString &Name, const FCaustic &Caustic, FString &OutWhy);
// Assets saved in order: false at the first that does not save, with OutWhy. OutHadFile holds the ones saved before it
// whose package was on disk already: once the step is taken back, SaveAgain writes them as they were; the rest are made
// by this call and nothing uses them. SaveAgain answers the packages that would not save.
bool SaveAssets(const TArray<UObject *> &Assets, TArray<UObject *> &OutHadFile, FString &OutWhy);
TArray<FString> SaveAgain(const TArray<UObject *> &Assets);
void WriteGlassParams(UMaterialInstanceConstant &Mi, const FVector3d &Index, const FLinearColor &Transmittance);
void WriteCausticParams(UMaterialInstanceConstant &Mi, const FCaustic &Caustic, UTexture2D &Texture, int32 Channel);

// The rig: the three caustic lights of a glass (found by tag and name, made when missing), set to the sun.
bool CausticLights(UWorld &World, const FString &Name, bool bCreate, TArray<ADirectionalLight *> &Out);
// The caustic as the lights draw it, read back from their light-function instances and the texture they sample.
bool ReadCaustic(const TArray<ADirectionalLight *> &Lights, FCaustic &Out, FString &OutWhy);
void AimCausticLights(const TArray<ADirectionalLight *> &Lights, const FSun &Sun, const FCaustic &Caustic, const TArray<UMaterialInstanceConstant *> &Functions);

// The caustic held to the frame: the view drawn in linear scene colour with everything, without the caustic lights,
// and without the sun as well, at one manual exposure. The sun's own difference calibrates the frame (k per channel: the
// frame's value of a white Lambertian surface under the sun's irradiance over pi; with Substrate's rough diffuse on, also
// the ground's departure from Lambert at the view, which the caustic lights share as they shine from the sun's own
// direction); the caustic lights' difference is
// held to what the traced share predicts at each pixel's world point (depth and normal from the frame) that sees the sun
// past everything off channel 1: the caustic lights are shadowed by what is on it, so the share lands on the first
// surface on channel 1 along the sun.
struct FMeasure {
  int32 Pixels = 0, Footprint = 0, SunPixels = 0, UnderGlass = 0;
  FVector3d K = FVector3d::ZeroVector, Rendered = FVector3d::ZeroVector, Predicted = FVector3d::ZeroVector;
  int32 Hidden = 0;           // pixels whose way to the sun something on channel 1 stops (the caustic lights' shadow: none predicted)
  int32 OffChannel = 0;       // pixels on a surface off channel 1, the sun not hidden (the caustic lights do not light it)
  double Correlation = 0;     // Pearson, luminance, over the footprint
  double ShadowLeft = -1;     // median share of the sun still drawn where the glass stands between it and the surface
};
bool Measure(UWorld &World, const FVector &Location, const FRotator &Rotation, float Fov, const FIntPoint &Size, const FSun &Sun, const FCaustic &Caustic,
             const TArray<ADirectionalLight *> &Lights, const AActor &GlassActor, const McpGlassOptics::FBvh &Glass, FMeasure &Out, FString &OutWhy);

// The glass actor a spec or payload names (label first, then object name), in a level the caller may reach.
AActor *FindGlass(UWorld &World, const FString &Name);
// The glass's name: the payload's name, else the actor's label.
FString GlassName(const TSharedPtr<FJsonObject> &Payload, const AActor &Glass);
// The compile's reply block on the traced caustic, and a vector as a JSON [x, y, z].
TSharedPtr<FJsonObject> DescribeCaustic(const FSpec &Spec, const FCaustic &Caustic);
TSharedPtr<FJsonValue> Json3(const FVector3d &V);
// What of Objects a path-restricted caller may not change (an actor or its component counts as its level's map), by
// actor label or package name; empty when it may change them all.
TArray<FString> OutsideCaller(const TArray<UObject *> &Objects);
FString LookNameFor(const FString &Name);
TSharedPtr<FJsonObject> Audit(UWorld &World, const TSharedPtr<FJsonObject> &Payload, FString &OutWhy, FString &OutCode);
} // namespace McpGlass

namespace McpGlassHandlers {
bool HandleGlass(UEngineWireSubsystem &Bridge, const FString &RequestId, const TSharedPtr<FJsonObject> &Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
}
