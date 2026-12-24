// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

namespace McpInspectHandlers
{
struct FMcpViewCapture;
}

// describe_view's saveAs and compareWith: the frames measured and compared (McpPerceptionDiffFrames) and the frames kept
// under a name (McpPerceptionDiff).
namespace McpPerception::Diff
{
/** A frame reduced to what the comparison reads. */
struct FViewMeasure
{
    FIntPoint Size = FIntPoint::ZeroValue;
    int32 BlocksX = 0; // whole 8 x 8 pixel blocks; the few pixels past the last one are left out
    int32 BlocksY = 0;
    TArray<uint8> Luma;         // per pixel
    TArray<FLinearColor> Shown; // per pixel: the colour as shown (sRGB, 0-1), what LDR-FLIP reads
    TArray<FLinearColor> BlockColour; // per block: its mean colour as shown (sRGB, 0-1)
    TArray<uint16> Actor;       // per sample (every second pixel of every second row): 1 + its label's index in Names, 0 for none
    TArray<FString> Names;
};

/** A frame kept under a name: the renderer's own noise per block and the camera it was taken from. */
struct FSavedView
{
    FViewMeasure Frame;
    TArray<float> NoiseFlip; // per pixel: the largest LDR-FLIP error between successive reads of the unchanged state
    FVector Location = FVector::ZeroVector;
    FRotator Rotation = FRotator::ZeroRotator;
    float Fov = 0.f;
    float Exposure = 0.f; // the exposure it was drawn at (FViewExposureHold)
    bool bExposure = false;
    uint64 Order = 0;
};

FViewMeasure MeasureFrame(const McpInspectHandlers::FMcpViewCapture& View);

/** Per pixel of two frames: the LDR-FLIP error (McpFlip, the frame seen on the default display at arm's length, as
 *  diff_look reads a look); false, with why, when they cannot be compared (two sizes, a size FLIP refuses). */
bool PixelFlip(const FViewMeasure& A, const FViewMeasure& B, TArray<float>& OutError, FString& OutWhy);

/** describe_view's change: the blocks changed beyond the renderer's noise (the saved frame's, and NowNoise when given), joined into regions named by the actors
 *  drawn there before and after; null, with why, when the frames cannot be compared. */
TSharedPtr<FJsonObject> CompareFrames(const FString& Name, const FSavedView& Saved, const FViewMeasure& Now,
                                      const TArray<float>* NowNoise, FString& OutWhy);
} // namespace McpPerception::Diff
