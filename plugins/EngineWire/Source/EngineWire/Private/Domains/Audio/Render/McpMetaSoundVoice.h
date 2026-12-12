// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Domains/Audio/McpMetaSoundRenderAssets.h"

#if MCP_HAS_GRAPH_IR_METASOUND
#include "Sound/SoundGenerator.h"

namespace Metasound
{
class FMetasoundGenerator;
}

// One job of a batch as it plays (McpMetaSoundRender.cpp runs the batches): its generator made once the audio of every
// Sound Wave it plays is in memory, then advanced one generator callback at a time from the core ticker.
namespace McpMetaSoundRender
{
struct FVoice
{
    FJob Job;
    TArray<FWaveAudio> Audio; // of the waves it plays: asked for until in memory, then held there until it ends
    ISoundGeneratorPtr Generator;
    Metasound::FMetasoundGenerator* Graph = nullptr;
    FDelegateHandle SetHandle;
    TSharedRef<bool, ESPMode::ThreadSafe> bSet = MakeShared<bool, ESPMode::ThreadSafe>(false);
    TArray<float> Buffer;
    FRendered Out;
    int32 Next = 0;
    bool bStarted = false;
    bool bDone = false;
};

enum class EStep : uint8
{
    Waiting,  // the graph is not set yet (or sounds nothing yet): its next callback is on the next tick
    Rendered, // a callback's frames are in
    Done,     // every frame wanted is in, or a one-shot's source finished
    Failed
};

/** Whether Caller may reach everything each voice's job plays (Reachable, judged as that caller whichever request is
 *  active now), each voice's waves taken from its graph as it is now; false with OutError when one reaches what it may
 *  not (the refusal names nothing it reached). */
bool Admit(TArray<FVoice>& Voices, const FCaller& Caller, FString& OutError);

/** Why a voice did not start within the bound: a wave it plays not in memory, or its graph unheard. */
FString Unstarted(const FVoice& Voice);

/** Why a started voice stopped before the frames its job asks: the frames it made, and whether its source finished. */
FString Stopped(const FVoice& Voice);

/** The voice's generator, made on the round of asking that finds the audio of every wave it plays in memory (never a
 *  wait); false with OutError when a wave has no audio or the source makes no generator. */
bool Prepare(FVoice& Voice, FString& OutError);

/** One generator callback: the requests due set first, then its frames kept from where the render starts. */
EStep Advance(FVoice& Voice, FString& OutError);

/** The voice's generator ended and released (once), its waves' audio let go, and a probe made for it marked garbage. */
void EndVoice(FVoice& Voice);
} // namespace McpMetaSoundRender
#endif
