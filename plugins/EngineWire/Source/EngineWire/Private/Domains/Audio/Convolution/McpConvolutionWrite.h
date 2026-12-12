// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Domains/Audio/Convolution/McpConvolutionSynth.h"

class AAudioVolume;
class UAudioImpulseResponse;
class USoundSubmix;
class USubmixEffectConvolutionReverbPreset;

// What bake_impulse_response writes for a room: its impulse response (stereo, one ear a channel, played mono-in
// true-stereo out: an omnidirectional source heard by two ears), a Convolution Reverb preset playing it, a submix
// running that preset, and the Audio Volumes sending to that submix.
namespace McpConvolutionWrite
{
/** The gain at which the engine's convolution plays Impulse at WantedDb (the room's level): played twice on a transient
 *  impulse response and preset (the level scales exactly as the samples do), so nothing that exists changes while the
 *  room is measured; false with OutError when the engine's convolution did not run. */
bool Level(const McpConvolutionSynth::FImpulse& Impulse, double WantedDb, double& OutGain, FString& OutError);

/** Impulse at Gain written into Ir, Preset set to play it as Level measured, and Submix's chain set to Preset alone. */
void Write(const McpConvolutionSynth::FImpulse& Impulse, double Gain, UAudioImpulseResponse& Ir, USubmixEffectConvolutionReverbPreset& Preset, USoundSubmix& Submix);

/** Volume sends to Submix before distance attenuation while the listener is inside it, its plate reverb off. */
void SendTo(AAudioVolume& Volume, USoundSubmix* Submix);
} // namespace McpConvolutionWrite
