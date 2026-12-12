// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "ContentStreaming.h"
#include "Domains/Audio/McpMetaSoundRender.h"
#include "UObject/StrongObjectPtr.h"

class USoundWave;

// The assets a render plays besides its graph: a probe source made for it (MakeProbe, McpMetaSoundRender.h), and the
// Sound Waves its graph plays, whose audio is in memory before its generator is made. A Wave Player's decoder never
// waits for audio: a chunk the audio stream cache does not hold yet is asked for and silence is played in its place
// (FSoundWaveProxyReader::PopAudio), so a wave whose audio is still loading starts late, by as long as the load takes.
// A streamed wave's zeroth chunk holds little more than its header, is the wave's own, and is read (waited on) by the
// decoder once the wave's platform data is built; its audio is in the later chunks, which come through the stream
// cache. Each of those is asked for the way the decoder asks (IAudioStreamingManager::GetLoadedChunk, not waiting, for
// playback) until every one is in, and its handle then holds it in memory until the render lets it go; waves whose
// streamed chunks the cache cannot hold at once are refused on the first round that knows their size. A wave that is
// not streamed holds all of its compressed audio once its resource is initialized, as its proxy initializes it on load
// (FSoundWaveProxy::InitializeFromWave).
namespace McpMetaSoundRender
{
#if MCP_HAS_GRAPH_IR_METASOUND
struct FWaveAudio
{
    TStrongObjectPtr<USoundWave> Wave;
    TArray<FAudioChunkHandle> Chunks; // by chunk index; the zeroth stays empty (it is the wave's own)
    bool bIn = false;                 // every chunk held (or, not streamed, its resource initialized)
};

enum class EWavesIn : uint8
{
    Waiting, // some audio is not in memory yet: asked for, ask again on a later tick
    In,      // all of it is, and held there
    Failed   // a wave has no audio to play
};

/** The Sound Waves Job plays: those its graph names (in its document's literals, and in those of the MetaSound graphs it
 *  references), those its parameters pass in, and Job.Waves. */
TArray<USoundWave*> PlayedWaves(const FJob& Job);

/** Whether the active caller may reach everything Job's render reaches (McpCapabilityPrincipal::
 *  ActiveRequestPermitsReferenceTo): its graph and every object that graph references (a literal's wave or any other
 *  asset, each MetaSound graph it plays as a node or a preset's parent, and all that each of those references in
 *  turn), each object its parameters pass in, and Job.Waves; its own paths or the engine's content (a probe is
 *  transient, in /Engine/Transient). */
bool Reachable(const FJob& Job);

/** The audio of each wave (nulls and repeats left out), none of it asked for yet. */
TArray<FWaveAudio> WaveAudio(const TArray<USoundWave*>& Waves);

/** One round of asking, never waiting: In once every wave's audio is in memory (held there by Waves until they are let
 *  go), Failed with OutError naming a wave that has no audio, or the sizes when the streamed chunks of the waves built
 *  so far are more than the audio stream cache holds at once, Waiting otherwise. */
EWavesIn AskWaves(TArray<FWaveAudio>& Waves, FString& OutError);

/** For a render that stopped waiting: the first wave whose audio is not in memory, and what it still lacks. */
FString WavesMissing(const TArray<FWaveAudio>& Waves);
#endif
} // namespace McpMetaSoundRender
