// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

class AAudioVolume;
class USoundSubmixBase;
class USubmixEffectConvolutionReverbPreset;

// How a listener inside an Audio Volume reaches a convolution reverb, as audit_impulse_response judges it: the volume's
// audible inside sends (a send's level as the mixer sets it for a sound 1 m off), the convolution presets in those
// submixes' effect chains, and whether the volume also applies a plate reverb. Only one route is measured as a whole:
// one audible send, to a submix whose chain is one Convolution Reverb, with no plate reverb over it. Any other route
// that reaches a convolution is named in Unsupported, and its rules are unchecked.
namespace McpConvolutionRoute
{
/** At most this many frames of an impulse response are played in an audit (8 s at 48 kHz, the bake's own longest). */
constexpr int32 MaxPlayFrames = 8 * 48000;

struct FRoute
{
    const USoundSubmixBase* Submix = nullptr;                     // the first audible send's submix that runs a convolution
    const USubmixEffectConvolutionReverbPreset* Preset = nullptr; // the first convolution preset it runs
    float Gain = 0.0f;                                            // that send's level for a sound 1 m off
    FString Unsupported;                                          // why the route is not measured as a whole; empty when it is
};

/** The volume's route to a convolution reverb; Preset null when no audible send reaches one. */
FRoute RouteOf(const AAudioVolume& Volume);

/** Two volumes play the same where their routes are the same (submix, preset, level, support) and they insulate alike. */
bool SameRoute(const AAudioVolume& A, const AAudioVolume& B);

/** Whether the route reaches an asset (its submix, preset or impulse response) outside a path-restricted caller's paths. */
bool Restricted(const FRoute& Route);

/** Why the route's impulse response is past what an audit plays (more than MaxPlayFrames frames); empty when it is not. */
FString PastBudget(const FRoute& Route);
} // namespace McpConvolutionRoute
