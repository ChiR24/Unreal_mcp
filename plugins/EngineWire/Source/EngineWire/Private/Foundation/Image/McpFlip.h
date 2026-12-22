// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

// FLIP perceptual image difference (Andersson et al. 2020, HDR-FLIP 2021) over engine images: what a viewer would see
// differ between a reference frame and a test frame, per pixel in [0, 1], with the statistics the paper's tool reports
// and the regions where the error is. The algorithm is McpFlipKernel.h (checked against NVIDIA's flip-evaluator); this
// is the engine-facing API, spreading the filter rows over the task graph.
namespace McpFlip
{
enum class ETone : uint8
{
    Aces,
    Hable,
    Reinhard
};

/** "aces", "hable" or "reinhard" in any case; false for anything else. */
ENGINEWIRE_API bool ParseTone(const FString& Text, ETone& OutTone);
const TCHAR* ToneName(ETone Tone);

/** Pixels per degree for a viewer DistanceM metres from a display WidthM metres wide with WidthPx pixels across.
 *  The defaults are the reference's (0.7 m from a 0.7 m wide 3840 pixel display: 67.02). */
double PixelsPerDegreeFromMonitor(double DistanceM = 0.7, double WidthPx = 3840.0, double WidthM = 0.7);

/** Pixels per degree when the frame is seen at the field of view it was rendered with (a capture shown as the camera
 *  saw it): WidthPx pixels across a horizontal field of view of FovDegrees, at the centre of the frame. */
ENGINEWIRE_API double PixelsPerDegreeFromFov(int32 WidthPx, double FovDegrees);

/** The summary the paper's tool reports: mean, the weighted median and quartiles (each pixel weighted by its own error,
 *  so they say where the error mass is), min and max, plus plain percentiles and a 100-bin histogram over [0, 1]. */
struct FStats
{
    double Mean = 0.0;
    double WeightedMedian = 0.0;
    double WeightedFirstQuartile = 0.0;
    double WeightedThirdQuartile = 0.0;
    double Min = 0.0;
    double Max = 0.0;
    double P95 = 0.0;
    double P99 = 0.0;
    TArray<int32> Histogram;
};

struct FResult
{
    FIntPoint Size = FIntPoint::ZeroValue;
    double PixelsPerDegree = 0.0;
    bool bHdr = false;
    ETone Tone = ETone::Aces;
    double StartExposure = 0.0; // HDR only
    double StopExposure = 0.0;
    int32 NumExposures = 0;
    TArray<float> Error;     // Size.X * Size.Y, row major, in [0, 1]
    TArray<uint16> Exposure; // HDR: the exposure index whose error was the largest at each pixel
    int32 NonFinitePixels = 0; // pixels of either image with a value that is not a number, read as black
    FStats Stats;
};

struct FHdrOptions
{
    ETone Tone = ETone::Aces;
    TOptional<double> StartExposure; // both or neither; computed from the reference when unset
    TOptional<double> StopExposure;
    TOptional<int32> NumExposures;   // one per stop, at least two, when unset
};

/** LDR-FLIP: both images display-encoded (sRGB), values clamped to [0, 1], Size.X * Size.Y pixels each (alpha is
 *  ignored; a value that is not a number reads as 0 and is counted in NonFinitePixels). False with
 *  OutError when the sizes do not match, the image is empty, or PixelsPerDegree is out of range (0, 1000]. */
ENGINEWIRE_API bool Ldr(const TArray<FLinearColor>& Reference, const TArray<FLinearColor>& Test, const FIntPoint& Size, double PixelsPerDegree,
         FResult& Out, FString& OutError);

/** HDR-FLIP: both images linear (scene-referred), negative and non-finite values read as 0. */
ENGINEWIRE_API bool Hdr(const TArray<FLinearColor>& Reference, const TArray<FLinearColor>& Test, const FIntPoint& Size, double PixelsPerDegree,
         const FHdrOptions& Options, FResult& Out, FString& OutError);

FStats Summarize(const TArray<float>& Error);

/** The plain P-quantile (P in [0, 1]) of Error, interpolated between neighbours. */
double Percentile(const TArray<float>& Error, double P);

/** Fraction of pixels whose error is above Threshold. */
double FractionAbove(const TArray<float>& Error, float Threshold);

/** The error map drawn with the magma colour map, as the paper's tool draws it (black no difference, yellow-white the
 *  largest). */
TArray<FColor> Magma(const TArray<float>& Error);

/** A connected area (4-neighbour) of pixels whose error is above a threshold. */
struct FRegion
{
    FIntRect Box;        // inclusive min, exclusive max
    int32 Pixels = 0;
    double MeanError = 0.0;
    double MaxError = 0.0;
    double ErrorMass = 0.0; // the sum of its pixels' errors: regions are ordered by it, largest first
    FIntPoint Peak = FIntPoint::ZeroValue;
};

/** The areas where Error is above Threshold, largest error mass first, at most MaxRegions, ignoring areas smaller than
 *  MinPixels. */
TArray<FRegion> Regions(const TArray<float>& Error, const FIntPoint& Size, float Threshold, int32 MaxRegions = 8, int32 MinPixels = 4,
                       int32* OutFound = nullptr);
} // namespace McpFlip
