// Copyright (c) 2025 EngineWire Contributors

#if MCP_HAS_SUBMIX_CONVOLUTION_REVERB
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

/** Impulse at Gain written into Ir, Preset set to play it as Level measured, and Submix's chain set to Preset alone at
 *  the engine's default levels. Only the assets change: the running audio device hears none of it (the effects already
 *  playing Preset keep what they play) until the bake stands and Apply passes it on, so a bake refused part way, whose
 *  outputs are put back, leaves the device playing what it played. */
void Write(const McpConvolutionSynth::FImpulse& Impulse, double Gain, UAudioImpulseResponse& Ir, USubmixEffectConvolutionReverbPreset& Preset, USoundSubmix& Submix);

/** Preset's settings and impulse response passed on to every effect playing it (the running audio device's, once a
 *  bake stands; one an audit makes reads them as it is made). */
void Apply(USubmixEffectConvolutionReverbPreset& Preset);

/** Volume sends to Submix before distance attenuation while the listener is inside it, its plate reverb off. */
void SendTo(AAudioVolume& Volume, USoundSubmix* Submix);
} // namespace McpConvolutionWrite

#endif
