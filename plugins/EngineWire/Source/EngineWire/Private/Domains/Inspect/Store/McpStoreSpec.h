// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

// A set of storefront images held to a store's spec (McpStoreSpec.cpp): each file's format, size on disk, resolution,
// aspect ratio and exposure, and the set's count and near duplicates (two images whose LDR-FLIP, at a common size, is
// below what tells them apart).
namespace McpStoreShots
{
struct FSpec
{
    int32 MinWidth = 1920;
    int32 MinHeight = 1080;
    double Aspect = 16.0 / 9.0;
    double AspectTolerance = 0.01; // relative
    int32 MinCount = 5;
    int32 MaxCount = 20;
    int64 MaxBytes = 10 * 1024 * 1024;
    TArray<FString> Formats = {TEXT("png"), TEXT("jpg"), TEXT("jpeg")};
    double MinLuma = 0.08, MaxLuma = 0.9;   // mean display luma
    double MaxClipped = 0.25;               // share of pixels crushed to black or blown to white
    double MinContrast = 0.05;              // standard deviation of display luma
    double DuplicateFlip = 0.08;            // mean LDR-FLIP at or below which two images count as the same shot
};

/** How a frame reads: mean and spread of its display luma, and the share of pixels at the ends. */
struct FExposure
{
    double MeanLuma = 0.0;
    double Contrast = 0.0;
    double Clipped = 0.0;
    double Grade = 0.0; // in [0, 1]: 1 for a well exposed, contrasty frame with nothing crushed or blown
};

/** The exposure of display-encoded Pixels. */
FExposure ExposureOf(const TArray<FLinearColor>& Pixels);

/** Pixels box-filtered from Size down to Target (Target no larger than Size). */
TArray<FLinearColor> Shrink(const TArray<FLinearColor>& Pixels, const FIntPoint& Size, const FIntPoint& Target);

/** The spec as the payload sets it over the defaults; false with OutError for a value out of range. */
bool ReadSpec(const TSharedPtr<FJsonObject>& Payload, FSpec& Out, FString& OutError);

/** The audit of Files (absolute paths) against Spec: {verdict pass|fail, count, images[], findings[], duplicates[], spec}. */
TSharedPtr<FJsonObject> AuditFiles(const TArray<FString>& Files, const FSpec& Spec, int32& OutFindings);
} // namespace McpStoreShots
