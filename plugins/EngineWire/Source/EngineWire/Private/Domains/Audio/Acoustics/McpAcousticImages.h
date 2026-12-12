// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Domains/Audio/Acoustics/McpAcousticTrace.h"

// Image sources for McpAcousticTrace: the plane sequences rays from the source met are the candidates; each is kept
// only when the path traced back from the receiver through its images meets those very planes and reaches the source.
namespace McpAcousticImages
{
constexpr double StepOff = 0.5; // cm off a surface before the next leg leaves it

struct FPlane
{
    FVector Normal = FVector::ZeroVector;
    double D = 0.0;
};
using FCandidates = TMap<FString, TArray<FPlane>>;

/** A plane's key: its normal to 1/500 and its offset to a centimetre. */
FString PlaneKey(const FVector& Normal, const FVector& Point);

/** The valid specular reflections at Receiver, earliest first, each energy relative to a sphere receiver of Radius. */
TArray<McpAcousticTrace::FReflection> Validate(const TArray<McpAcoustic::FSurface>& Surfaces, const McpAcousticTrace::FTrace& Trace,
                                               const FVector& Source, const FVector& Receiver, const FCandidates& Candidates,
                                               const McpAcoustic::FBands& AirPerCm, double Radius);
} // namespace McpAcousticImages
