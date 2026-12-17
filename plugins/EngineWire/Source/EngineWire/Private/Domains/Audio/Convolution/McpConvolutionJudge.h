// Copyright (c) 2025 EngineWire Contributors

#if MCP_HAS_SUBMIX_CONVOLUTION_REVERB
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
// room's, the just noticeable difference ISO 3382-1 gives, both read over the span the room's was: T30Over), early
// (EDT in every band within 5%), clarity (C80 in every
// band within 1 dB, its JND), level (mid-band reflected sound within 1 dB of the room's over the direct sound at 1 m),
// onset (the first reflection within 2 ms), insulation (as audit_acoustics judges it). A send's level scales what it
// plays (a muted send reaches no reverb); every volume that wins over part of a room is judged, one of each route that
// plays the same (McpConvolutionRoute); a reverb that cannot be played fails decay. A rule with no measurement behind
// it is marked unchecked and does not pass: a route outside the one measured whole (one send, one convolution, no
// plate reverb), outside the caller's paths or past the audit's play budget; a band rule with no band of the room's
// T30 measured; a decay the played response does not measure where the room's is; an indoor room never traced.
namespace McpConvolutionJudge
{
struct FVerdict
{
    TArray<TSharedPtr<FJsonValue>> Rules;
    TMap<int32, McpConvolutionPlay::FMeasure> Played; // what the route over most of the room plays, by room; none when it was not played
    int32 Failed = 0;
};

FVerdict Judge(UWorld* World, const McpAcousticAnalysis::FResult& Result);

/** A measure as JSON: t30, t30Measured, edt, c80 per band, levelDb, onsetMs, iacc. */
TSharedPtr<FJsonObject> MeasureJson(const McpConvolutionPlay::FMeasure& Measure);
} // namespace McpConvolutionJudge

#endif
