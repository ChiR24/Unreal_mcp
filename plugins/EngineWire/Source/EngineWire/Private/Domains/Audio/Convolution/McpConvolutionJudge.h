// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Domains/Audio/Acoustics/McpAcousticAnalysis.h"
#include "Domains/Audio/Convolution/McpConvolutionPlay.h"

class UWorld;

// audit_impulse_response's rules, read off the level's Audio Volumes that send to a submix running a Convolution
// Reverb, its impulse response played offline through the engine's own convolution (McpConvolutionPlay) and measured
// against the room as traced: coverage (95% of a room's air under such a volume), conflict (no two top-priority
// volumes sending to different convolution submixes over one spot), decay (T30 in every octave band within 5% of the
// room's, the just noticeable difference ISO 3382-1 gives), early (EDT in every band within 5%), clarity (C80 in every
// band within 1 dB, its JND), level (mid-band reflected sound within 1 dB of the room's over the direct sound at 1 m),
// onset (the first reflection within 2 ms), insulation (as audit_acoustics judges it).
namespace McpConvolutionJudge
{
struct FVerdict
{
    TArray<TSharedPtr<FJsonValue>> Rules;
    TMap<int32, McpConvolutionPlay::FMeasure> Played; // what the main volume plays, by room
    int32 Failed = 0;
};

FVerdict Judge(UWorld* World, const McpAcousticAnalysis::FResult& Result);

/** A measure as JSON: t30, edt, c80 per band, levelDb, onsetMs, iacc. */
TSharedPtr<FJsonObject> MeasureJson(const McpConvolutionPlay::FMeasure& Measure);
} // namespace McpConvolutionJudge
