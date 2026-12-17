// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Domains/Audio/Acoustics/McpAcousticAnalysis.h"

class AAudioVolume;
class UWorld;

// audit_acoustics's rules, read off the level's Audio Volumes against the rooms as traced, the engine's reverb heard
// for each volume's Reverb Effect: coverage (95% of a room's air under a volume that applies a reverb), conflict (no two
// volumes of the top priority with different reverbs over one spot), decay (heard mid-band T30 within 5% of the room's,
// the just noticeable difference ISO 3382-1 gives), high (T30 at 2-4 kHz over mid within 10%), balance (early over late
// within 2 dB), level (wet over dry within 2 dB), delay (first reflection within 2 ms), insulation (exterior volume
// within 1.5 dB, low-pass cutoff within a third of an octave). A rule the volume misses only as far as the best fit
// of the engine's plate reverb misses it too is marked limit: the plate cannot play that room, and the verdict is
// limited rather than fail (a convolution reverb from bake_impulse_response can). Every volume that wins over part of a
// room is judged, one of each that plays the same. A rule with no measurement behind it (the room's or the volume's T30
// estimated rather than measured, a Reverb Effect outside the caller's paths, an indoor room whose decay could not be
// read) is marked unchecked and does not pass. Two top-priority volumes over one spot conflict when they apply
// different reverbs or the same at different wet levels; coverage is read on the room's coverage sample.
namespace McpAcousticJudge
{
struct FVerdict
{
    TArray<TSharedPtr<FJsonValue>> Rules;
    int32 Failed = 0;  // rules missed that the plate reverb could have met, and rules unchecked
    int32 Limited = 0; // rules missed at the plate reverb's reach
    TArray<FString> Volumes; // the Audio Volumes judged, by label
};

FVerdict Judge(UWorld* World, const McpAcousticAnalysis::FResult& Result);

/** The volumes that win somewhere in a room (Count: how many of its Samples each wins), one of each group that plays the
 *  same (Same), the one over most of the room first, each with its group's share of the room; a room has one most often. */
template <typename FSame>
TArray<TPair<AAudioVolume*, double>> Winners(const TMap<AAudioVolume*, int32>& Count, int32 Samples, FSame Same)
{
    TArray<TPair<AAudioVolume*, double>> Out;
    for (const TPair<AAudioVolume*, int32>& Pair : Count)
    {
        TPair<AAudioVolume*, double>* Group = Out.FindByPredicate([&](const TPair<AAudioVolume*, double>& Each) { return Same(*Each.Key, *Pair.Key); });
        const double Share = double(Pair.Value) / FMath::Max(1, Samples);
        if (!Group)
        {
            Out.Add({Pair.Key, Share});
        }
        else
        {
            Group->Key = Share > Count[Group->Key] / double(FMath::Max(1, Samples)) ? Pair.Key : Group->Key;
            Group->Value += Share;
        }
    }
    Out.Sort([](const TPair<AAudioVolume*, double>& A, const TPair<AAudioVolume*, double>& B) { return A.Value > B.Value; });
    return Out;
}

/** " (Volume, over N% of the room)" when a room has more than one group of Winners, else empty. */
FString ShareText(const AAudioVolume& Volume, int32 Groups, double Share);

/** Why an indoor room traced without a decay to read is not judged (too small for a receiver, or a decay that did not
 *  fall 35 dB in the mid bands), for a decay rule it fails. */
FString UncheckedText(const McpAcousticAnalysis::FRoomResult& Room);

/** pass, limited or fail. */
const TCHAR* VerdictWord(const FVerdict& Verdict);
} // namespace McpAcousticJudge
