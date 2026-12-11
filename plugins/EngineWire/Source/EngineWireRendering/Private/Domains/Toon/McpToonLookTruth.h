// Copyright (c) 2025 EngineWire Contributors
// The toon audit's ground truth and measures (McpToonLookTruth.cpp).
#pragma once

#include "Domains/Toon/McpToonLook.h"

namespace McpToonLook {
struct FTruth {
  TArray<bool> Silhouette; // the nearer pixel of an actor-to-actor or actor-to-sky boundary
  TArray<bool> Any;        // silhouettes, self-occlusions and folds
};
// Depth: SCS_SceneDepth (cm, R); Normal: SCS_Normal (world normal, RGB); both at the probe's size.
FTruth Contours(const FProbe &Probe, const TArray<FLinearColor> &Depth, const TArray<FLinearColor> &Normal, double CreaseDegrees);
// Pixels of the outline: the outline painted black and then white (no bloom, no vignette), each channel of the pixel
// lifted by more than half the way from black to white, which the scene itself cannot do between the two frames.
TArray<bool> Drawn(const TArray<FLinearColor> &Dark, const TArray<FLinearColor> &Light);

struct FOutlineScore {
  int32 Silhouettes = 0, Drawn = 0, Covered = 0; // Covered: true contour pixels the outline reaches, what its width is over
  double Recall = 0, Precision = 0, Width = 0;
};
FOutlineScore ScoreOutline(const FTruth &Truth, const TArray<bool> &DrawnMask, const FIntPoint &Size, double Width);

struct FBandScore {
  int32 Pixels = 0, Interior = 0;
  double Share = 0, Slope = 0; // stops of log2(final / base) per stop of light, with the albedo held (partial regression)
  bool bMeasured = false;
};
// Final: the look's final frame (display-encoded); Base: SCS_BaseColor.
TArray<FBandScore> ScoreBands(const FProbe &Probe, const FParams &Params, const TArray<FLinearColor> &Final, const TArray<FLinearColor> &Base, const TArray<bool> &DrawnMask);
// The log-average luminance of a display-encoded frame (linearised), leaving out the pixels Skip marks.
double LogAverage(const TArray<FLinearColor> &Final, const TArray<bool> &Skip);
} // namespace McpToonLook
