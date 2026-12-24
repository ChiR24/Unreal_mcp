// Copyright (c) 2025 EngineWire Contributors
// Toon looks (build_environment compile_toon_look, audit_toon_look): a level drawn as cel animation, by one post-process
// material on an unbound volume, its numbers solved from the level as the view shows it.
//
// Bands: the light each surface pixel receives is read as s = log2(luminance of the lit frame / luminance of its base
// colour), so the albedo is taken out and only light is quantised. The band thresholds and the level each band is drawn
// at are the Lloyd-Max quantiser of the frame's own s distribution (Lloyd 1957 / Max 1960: the thresholds the midpoints
// of the levels, each level the mean of its cell, iterated to a fixed point), which gives the least squared error in
// stops for that many bands and keeps the frame's mean s in its hard bands (the softened edges move the drawn mean a
// little, which the audit's exposure rule measures). Each band is painted flat, as a cel is: a pixel's base colour lit
// by its band's light colour (the mean colour, at unit luminance, of the light its pixels received; a black base colour
// is painted in that light colour) at its band's level (luminance base * 2^level), with a soft edge between bands of
// `softness` stops. Inside a band the frame then depends on the albedo alone.
// Outlines: a contour is where the view-space depth stops being a plane or the normal turns. A plane's inverse depth is
// affine in screen space, so its second difference across the outline width is exactly zero, and a silhouette or a
// fold makes it jump: the depth term is |second difference of 1/z| / (1/z). The normal term is 1 - the least cosine
// between a pixel's normal and its neighbours'. Each term's threshold is Otsu's (1979) for its own histogram over the
// view, the split that best separates flat from edge; a given threshold replaces it.
// The audit draws the look and holds it to what was asked, against ground truth the look's own shader does not make:
// each actor in view is drawn with its own custom stencil, so silhouettes are where the stencil changes; folds are where
// neighbouring normals of one actor turn more than creaseDegrees. Rules: material, bands (every band holds at least
// minBandShare of the lit surface), flatness (inside a band the final frame over the base colour varies by at most
// flatness), exposure (the log-average with the look within a quarter stop of without), outlines (recall of the true
// contours, precision of the drawn outline, its width) and looks (kept looks judged again with FLIP).
#pragma once

#include "CoreMinimal.h"
#include "Domains/Inspect/Look/McpLookCamera.h"

class FJsonObject;
class UWorld;
class APostProcessVolume;
class UMaterialInstanceConstant;
class UMaterial;
class AActor;
struct FWeightedBlendables;

namespace McpToonLook {
constexpr int32 MaxBands = 6;

// The Lloyd-Max quantiser of Values (s, stops) into Bands cells: Thresholds (Bands - 1, rising) and Levels (Bands).
// A cell left empty while another holds two distinct values is given half of that one; with fewer distinct values than
// cells (Distinct), some stay empty.
struct FQuantizer {
  TArray<double> Thresholds, Levels, Shares;
  double Distortion = 0; // mean squared error, stops squared
  double MeanIn = 0, MeanOut = 0; // MeanOut: the hard bands' mean (each value at its cell's level)
  int32 Iterations = 0, Distinct = 0;
};
FQuantizer LloydMax(const TArray<float> &Values, int32 Bands, int32 MaxIterations = 200);
// Otsu's threshold of Values: the split of their histogram (Bins bins) that maximises the between-class variance.
double Otsu(const TArray<float> &Values, int32 Bins = 256);

struct FSpec {
  int32 Bands = 3;
  double Softness = 0.08;      // stops across a band edge
  double OutlineWidth = 2;     // pixels; 0: no outline
  FLinearColor OutlineColor = FLinearColor(0.02f, 0.02f, 0.025f);
  bool bDepthEdges = true, bNormalEdges = true;
  double DepthThreshold = -1;  // below 0: Otsu's
  double NormalThreshold = -1; // below 0: 1 - cos(CreaseDegrees)
  double CreaseDegrees = 40;   // the fold the normal term outlines, the same the audit's ground truth calls a fold
  FString Folder = TEXT("/Game/EngineWire/Toon");
  FString Name = TEXT("Toon");
  FVector ViewLocation = FVector::ZeroVector;
  FRotator ViewRotation = FRotator::ZeroRotator;
  double Fov = 90;
  bool bView = false, bFov = false; // bFov: fieldOfView given, kept whatever pose the view takes
};
// Every number refused outside its range (never clamped), before it is converted or used.
bool ReadSpec(const TSharedPtr<FJsonObject> &Payload, FSpec &Out, FString &OutWhy);
// compile_toon_look's keepLook, lookWidth, lookSource and playTestHoldSeconds, checked before anything is changed.
bool ReadKeep(const TSharedPtr<FJsonObject> &Payload, FString &OutWhy);

struct FView {
  FVector Location;
  FRotator Rotation;
  double Fov = 90;
  FIntPoint Size = FIntPoint(320, 184); // whole steps of 8, as scene textures are sized (McpLookCamera.h)
};
bool ResolveView(const FSpec &Spec, FView &Out, FString &OutWhy);
// Whether Bounds may show in View (a sphere against the view's four side planes, and not wholly behind the eye).
bool InView(const FView &View, const FBoxSphereBounds &Bounds);
// The actors the audit's ground truth draws with a stencil of their own: each with a drawn primitive that may show in View.
TArray<AActor *> StencilActors(UWorld &World, const FView &View);
// The stencils a frame holds (1-255): with more actors in view the probe draws a second digit, so a pair of stencils
// tells up to MaxStencils^2 actors apart; past that some share one and the audit leaves the outlines unjudged.
constexpr int32 MaxStencils = 255;

// The two materials, made once per project under /Game/EngineWire/Toon and shared by every look: the look (scene
// colour after depth of field, before the tone mapper) and its probe (replacing the tone mapper, writing what the look's
// shader reads, so the solve and the audit see the frame as the shader does). Their shaders compile once; a look is an
// instance of the first with its numbers as parameters.
// Every package compile_toon_look of Name may change: the two shared materials and the look's instance.
TArray<FString> LookPackages(const FString &Name);
UMaterial *LookMaterial(FString &OutWhy);
UMaterial *ProbeMaterial(FString &OutWhy);
// The look's (bProbe: the probe's) material as installed, never made or rebuilt: null, with why, when it is missing or
// from another build, which compile_toon_look brings up to date. For the audit and the probe, which write nothing.
UMaterial *InstalledMaterial(bool bProbe, FString &OutWhy);
FString ShaderCode(bool bProbe);

struct FParams {
  FQuantizer Bands;
  TArray<FLinearColor> Tints; // each band's light colour, unit luminance
  double Softness = 0.08, Width = 2, DepthThreshold = 1, NormalThreshold = 1;
  FLinearColor OutlineColor;
  bool bOutline = true;
};
void WriteParams(UMaterialInstanceConstant &Instance, const FParams &Params);
bool ReadParams(const UMaterialInstanceConstant &Instance, FParams &Out);

// The look's volume (tag MCP_ToonLook, else the first unbound volume, made when bCreate) and the instance on it.
inline const TCHAR *const VolumeTag = TEXT("MCP_ToonLook");
APostProcessVolume *FindVolume(UWorld &World, bool bCreate, bool &bOutMade);
UMaterialInstanceConstant *InstanceOn(const APostProcessVolume &Volume);
void SetLookWeight(APostProcessVolume &Volume, UMaterialInstanceConstant *Instance, float Weight);
// Instance drawn at weight 1 on the blendables as the volume's one look: any other look's instance is taken off them.
void KeepOnlyLook(FWeightedBlendables &Blendables, UMaterialInstanceConstant *Instance);

// One probe frame: s (stops), the band each pixel falls in, and the two edge terms, per pixel; Surface false on sky.
struct FProbe {
  FIntPoint Size;
  TArray<float> S, DepthTerm, NormalTerm;
  TArray<int32> Band, Stencil;
  TArray<bool> Surface;
  TArray<FLinearColor> Hue; // the colour of the light received, unit luminance
  double SNoise = 0; // the standard deviation of s from one frame to the next (Lumen's sampling noise), stops
  int32 StencilActors = 0; // actors given stencils (bStencil); Stencil is digit 0 + 256 * digit 1 past MaxStencils
};
// Draws the probe with Params (the look's own numbers) through the volume; false when nothing could be drawn. Through
// Eye when given, so frames the caller draws after it carry the same history (Lumen's, eye adaptation) as the probe's.
bool Probe(UWorld &World, APostProcessVolume &Volume, const FView &View, const FParams &Params, bool bStencil, FProbe &Out, FString &OutWhy,
           McpLook::FFrameCamera *Eye = nullptr);
// Otsu's split of an edge term in log10, over the pixels clearly above the flat surface's noise.
double EdgeThreshold(const FProbe &Probe, const TArray<float> &Term);
// Each band's light colour: the mean, at unit luminance, of the colour of the light its pixels received.
TArray<FLinearColor> BandTints(const FProbe &Probe, const FQuantizer &Bands);
// The instance a look is kept as, /Game/EngineWire/Toon/MI_Toon_<Name>, made when missing.
// bOutMade: it is new, and no part of an open undo step: undo would leave a dead object over the file compile saves, and
// refuse the next compile of this name.
UMaterialInstanceConstant *KeptInstance(const FString &Name, UMaterial &Parent, bool &bOutMade, FString &OutWhy);
// Whether compile may keep Name's look there: nothing at the path, or an instance of M_ToonLook an earlier compile kept;
// anything else is refused (OutCode ASSET_EXISTS, or McpCheckNewAssetPath's), never written over or drawn.
bool KeptInstanceFree(const FString &Name, FString &OutWhy, FString &OutCode);
// What a path-restricted caller may not reach of what a compile or an audit changes or reads, by actor label or package
// name: the level, the look's volume (or the level a volume would be made in), Packages, and the actors the audit's
// ground truth stamps with stencils; empty when it may reach them all.
TArray<FString> OutsideCaller(UWorld &World, const APostProcessVolume *Volume, const TArray<FString> &Packages, const FView &View);
// audit_toon_look's thresholds, each in its range: false with OutWhy otherwise.
// lookThreshold and lookRegionShare (0.0001 to 1) are checked here too, for the kept looks judged.
struct FAuditLimits {
  double MinShare = 0.01, MaxFollow = 0.3, MinRecall = 0.9, MinPrecision = 0.8;
};
bool ReadAuditLimits(const TSharedPtr<FJsonObject> &Payload, FAuditLimits &Out, FString &OutWhy);
// The cameras the probe and the audit draw through (McpLookCamera.h): no temporal anti-aliasing, so frames drawn moments
// apart agree pixel by pixel along the contours judged; bExact also without lens effects, for frames read as exact colours.
TUniquePtr<McpLook::FFrameCamera> Camera(UWorld &World, const FView &View, bool bExact);

// The look a toon look is kept as by default: Toon_<name>.
FString LookNameFor(const FString &Name);
// OutOutside: with PATH_NOT_PERMITTED, what of the look the caller may not reach (OutsideCaller).
TSharedPtr<FJsonObject> Audit(UWorld &World, const TSharedPtr<FJsonObject> &Payload, FString &OutWhy, FString &OutCode, TArray<FString> *OutOutside = nullptr);
} // namespace McpToonLook

class UEngineWireSubsystem;
class FMcpBridgeWebSocket;
namespace McpToonHandlers {
bool HandleToonLook(UEngineWireSubsystem &Bridge, const FString &RequestId, const TSharedPtr<FJsonObject> &Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
}
