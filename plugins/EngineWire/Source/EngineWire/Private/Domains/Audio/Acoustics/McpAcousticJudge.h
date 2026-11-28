// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Domains/Audio/Acoustics/McpAcousticAnalysis.h"

class UWorld;

// audit_acoustics's rules, read off the level's Audio Volumes against the rooms as traced, the engine's reverb heard
// for each volume's Reverb Effect: coverage (95% of a room's air under a volume that applies a reverb), conflict (no two
// volumes of the top priority with different reverbs over one spot), decay (heard mid-band T30 within 5% of the room's,
// the just noticeable difference ISO 3382-1 gives), high (T30 at 2-4 kHz over mid within 10%), balance (early over late
// within 2 dB), level (wet over dry within 2 dB), delay (first reflection within 2 ms), insulation (exterior volume
// within 1.5 dB, low-pass cutoff within a third of an octave). A rule the volume misses only as far as the best fit
// of the engine's plate reverb misses it too is marked limit: the plate cannot play that room, and the verdict is
// limited rather than fail (a convolution reverb from bake_impulse_response can).
namespace McpAcousticJudge
{
struct FVerdict
{
    TArray<TSharedPtr<FJsonValue>> Rules;
    int32 Failed = 0;  // rules missed that the plate reverb could have met
    int32 Limited = 0; // rules missed at the plate reverb's reach
    TArray<FString> Volumes; // the Audio Volumes judged, by label
};

FVerdict Judge(UWorld* World, const McpAcousticAnalysis::FResult& Result);

/** pass, limited or fail. */
const TCHAR* VerdictWord(const FVerdict& Verdict);
} // namespace McpAcousticJudge
