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
// The most photons a compile traces: the trace runs on the editor's thread, and holds up to three landings a photon until
// the grid is drawn.
constexpr int32 MaxPhotons = 1000000;

struct FSpec {
  FString Actor, Name, Glass = TEXT("bk7"); // Name: the request's name, else the glass's label (GlassName)
  FLinearColor Tint = FLinearColor::White; // transmittance through ThicknessCm
  double ThicknessCm = 1;
  int32 Photons = 400000, Texels = 256, Neighbours = 24;
};
bool ReadSpec(const TSharedPtr<FJsonObject> &Payload, FSpec &Out, FString &OutWhy);
// The audit's bars, each 0 to 1 (refused outside, and when not a number): what compile_glass's proof is held to too.
struct FBars {
  double MinCorrelation = 0.8, FluxTolerance = 0.25, MaxShadowLeft = 0.1;
};
bool ReadBars(const TSharedPtr<FJsonObject> &Payload, FBars &Out, FString &OutWhy);
// The kept look's request (keepLook's name, lookWidth a whole 64 to 2048, lookSource ldr or hdr), checked before anything
// is written; the look itself is kept after the compile (McpLightingMood::KeepLook).
bool ReadLook(const TSharedPtr<FJsonObject> &Payload, FString &OutWhy);

// The sun the caustics come from: the level's atmosphere sun, else its brightest directional light, of those that light
// the level now (shown, affecting the world, some intensity) and are no glass's caustic light.
struct FSun {
  ADirectionalLight *Light = nullptr;
  FVector3d Dir;              // the way its light travels
  double HalfAngle = 0;       // radians, half its light source angle
  FLinearColor Irradiance;    // lux per channel arriving on a plane across it (colour, intensity, atmosphere)
};
bool FindSun(UWorld &World, FSun &Out, FString &OutWhy);

// The glass's triangles in world space, cm, each mesh's shells closed and wound out of the solid (CloseShells); its
// volume and area.
bool GlassTriangles(AActor &Actor, McpGlassOptics::FTriangles &Out, double &OutVolume, double &OutArea, FString &OutWhy);

// The traced caustic: per channel, the share of the sun on a W x H grid over the plane (origin, U, V across the sun),
// normalised to its maximum (Max).
struct FCaustic {
  FVector3d Origin, U, V;
  double U0 = 0, V0 = 0, Size = 0; // the grid covers [U0, U0 + Size] x [V0, V0 + Size]
  int32 Texels = 0;
  TArray<FLinearColor> Share; // Texels^2, each channel over its Max
  FVector3d Max = FVector3d::ZeroVector;
  // Shares of the flux onto the glass, per channel: landed after going through the glass (Transmitted), landed after the
  // glass's outside reflected it (Reflected); of what landed, beyond the grid (Outside) or where the lights along the sun
  // cannot put it (Undrawn), both left out of the texture.
  FVector3d Transmitted = FVector3d::ZeroVector, Reflected = FVector3d::ZeroVector;
  FVector3d Outside = FVector3d::ZeroVector, Undrawn = FVector3d::ZeroVector;
  FVector3d Index = FVector3d::ZeroVector;
  double MeanChordCm = 0; // 4 V / S: the mean path through the glass of light crossing it from every direction
  int32 Emitted = 0, OnGlass = 0, Landed = 0, Lost = 0;
  int32 LandedPhotons = 0; // photons on the glass that landed in at least one channel
  // Photons whose line meets the glass but that something in the level stops before it: the glass's shade, by the actor
  // whose part casts it (label, photons stopped), most first; the parts that cast it. OnGlass counts only the photons
  // that reach the glass; Unresolved those whose way back to the sun the search could not follow to an end.
  int32 Shaded = 0, Unresolved = 0;
  TArray<TPair<FString, int32>> ShadedBy;
  TArray<TWeakObjectPtr<UPrimitiveComponent>> ShadeParts;
  TArray<TWeakObjectPtr<UPrimitiveComponent>> Receivers;
  double Seconds = 0;
};
// What first stops the sun on the way from At towards it (ToSun, unit), traced from At itself: a visible primitive that
// casts shadows, as the engine's sun is stopped, found through the level's collision with Query's ignored actors left
// out (By null: the sun is seen). With bCausticChannel only a primitive on lighting channel 1 stops it, as only those
// shadow the caustic lights. The search passes at most MaxPassed primitives that do not stop the sun: past them it is
// unresolved (bResolved false), neither seen nor stopped.
struct FSunRay {
  const UPrimitiveComponent *By = nullptr;
  bool bResolved = true;
  bool Seen() const { return bResolved && !By; }
};
constexpr int32 MaxPassed = 32;
FSunRay SunBlocker(UWorld &World, const FVector3d &At, const FVector3d &ToSun, FCollisionQueryParams Query, bool bCausticChannel = false);
// What shades the glass now: the actors whose parts stop the sun on its way to the glass along a Grid x Grid scan of the
// glass's silhouette across the sun's centre, each with the share of the silhouette it shades and whether a part of it
// that does is on lighting channel 1, most first. OutUnresolved: the scan's rays SunBlocker could not follow to an end.
struct FShade {
  AActor *Actor = nullptr;
  double Share = 0;
  bool bOnCausticChannel = false;
};
TArray<FShade> ShadeOf(UWorld &World, AActor &Glass, const McpGlassOptics::FBvh &Bvh, const FSun &Sun, int32 &OutUnresolved, int32 Grid = 64);
// False with OutWhy when no photon reaches the glass (none meets it, or the sun is stopped before it everywhere: Shaded),
// when none of the light lands where the lights can draw it, and when no channel holds Neighbours photons on the grid.
bool Trace(UWorld &World, AActor &Glass, const FSun &Sun, const FSpec &Spec, FCaustic &Out, FString &OutWhy);
// A landing kept for the texture: where on the plane across the sun (U, V, cm from the glass's centre), the flux it
// carries (W) and its channel.
struct FLanding {
  float U = 0, V = 0, W = 0;
  uint8 C = 0;
};
// The caustic's grid and texture from the landings (Trace's last step; McpGlass.h FCaustic, Origin/U/V already set):
// square, over the landings' flux from its 1st to its 99th percentile on each axis, both ends inside, two dark texels each
// side; per channel the k-nearest-neighbour density over the sun's (FluxOnGlass the flux onto the glass, for Outside).
// False with OutWhy when no channel holds Neighbours photons on the grid (every share would be zero).
bool DrawGrid(const TArray<FLanding> &Landings, int32 Texels, int32 Neighbours, double FluxOnGlass, FCaustic &Out, FString &OutWhy);
// The share of the sun at world point P, per channel (not normalised); zero outside the grid.
FVector3d ShareAt(const FCaustic &C, const FVector3d &P);

// Materials: the shared glass and light-function parents (made or brought up to date) and their dark default texture,
// in Folder; each level's glasses' own instances and textures in GlassFolder, Folder and the level's map path (so two
// levels' glasses of one name keep their own).
FString GlassFolder(const UWorld &World);
// Every package compile_glass of Name in Dir may change, the shared parents and their texture included.
TArray<FString> AssetPackages(const FString &Dir, const FString &Name);
// The glass's own assets may be written: each absent, or of its kind (McpCheckOwnOutputPath: ASSET_EXISTS for another
// kind) and with no unsaved changes (UNSAVED_CHANGES: saving the compile's would save them too).
bool CheckOwnAssets(const FString &Dir, const FString &Name, FString &OutWhy, FString &OutCode);
UMaterial *GlassParent(FString &OutWhy);
UMaterial *CausticParent(FString &OutWhy);
void WriteGlassParams(UMaterialInstanceConstant &Mi, const FVector3d &Index, const FLinearColor &Transmittance);
void WriteCausticParams(UMaterialInstanceConstant &Mi, const FCaustic &Caustic, UTexture2D &Texture, int32 Channel);
// A glass's own assets in Dir (MI_Glass_<name>, T_Caustic_<name>, MI_GlassCaustic_<name>_R/G/B) written as one: each
// made, or brought to this compile's values in memory with what it held kept aside, then saved together, before the
// level is changed. Restore puts every one back as it was before Write (saved again where its package had a file) and
// deletes those Write made, so a refusal at any later step leaves them as they were; it answers what it could not put back.
class FGlassAssets {
public:
  UMaterialInstanceConstant *Glass = nullptr;
  UTexture2D *Texture = nullptr;
  TArray<UMaterialInstanceConstant *> Functions;
  bool Write(const FString &Dir, const FString &Name, UMaterial &GlassMaterial, UMaterial &Function, const FCaustic &Caustic, const FLinearColor &Transmittance, FString &OutWhy);
  bool Save(FString &OutWhy);
  TArray<FString> Restore();

private:
  TArray<TFunction<void()>> PutBack; // per asset Write found: its earlier values put back in memory
  TArray<UObject *> HadFile;         // of those, the ones whose package had a file: saved again once put back
  TArray<FString> Made;              // the object paths of the assets Write made
  template <typename T> T *Take(const FString &Dir, const FString &AssetName, FString &OutWhy);
};

// The rig: the three caustic lights of a glass (found by tag and name, made when missing), set to the sun. False with
// OutAmbiguous when two lights carry one channel's tag or one light carries two: neither is used or changed.
bool CausticLights(UWorld &World, const FString &Name, bool bCreate, TArray<ADirectionalLight *> &Out, FString &OutAmbiguous);
// The actor other than Glass that wears glass Name's instance (in Dir) on a mesh: the name is that glass's. Null when none.
AActor *OtherGlass(UWorld &World, const AActor &Glass, const FString &Dir, const FString &Name);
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
  int32 ShadowSamples = 0; // pixels behind the glass with sun to compare against (ShadowLeft is their median)
  int32 Unresolved = 0;    // pixels whose way to the sun SunBlocker could not follow to an end: left out
  FVector3d K = FVector3d::ZeroVector, Rendered = FVector3d::ZeroVector, Predicted = FVector3d::ZeroVector;
  int32 Hidden = 0;           // pixels whose way to the sun something on channel 1 stops (the caustic lights' shadow: none predicted)
  int32 OffChannel = 0;       // pixels on a surface off channel 1, the sun not hidden (the caustic lights do not light it)
  double Correlation = 0;     // Pearson, luminance, over the footprint
  double ShadowLeft = 0;      // median share of the sun still drawn where the glass stands between it and the surface
  FVector3d Active = FVector3d::ZeroVector; // 1 for each channel the sun emits (calibrated), 0 for one it does not
};
bool Measure(UWorld &World, const FVector &Location, const FRotator &Rotation, float Fov, const FIntPoint &Size, const FSun &Sun, const FCaustic &Caustic,
             const TArray<ADirectionalLight *> &Lights, const AActor &GlassActor, const McpGlassOptics::FBvh &Glass, FMeasure &Out, FString &OutWhy);

// The glass actor a spec or payload names, in a level the caller may reach: by object path, else by object name or label
// when exactly one actor answers to it (ACTOR_AMBIGUOUS names them when several do; ACTOR_NOT_FOUND when none).
AActor *FindGlass(UWorld &World, const FString &Name, FString &OutWhy, FString &OutCode);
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
