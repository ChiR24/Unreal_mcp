// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "AudioParameter.h"
#include "Domains/AssetWorkflow/GraphIr/McpGraphIrMetaSound.h"
#include "UObject/StrongObjectPtr.h"

class UMetaSoundSource;
class USoundWave;

// MetaSound sources played offline through the engine's own generator (UMetaSoundSource::CreateSoundGenerator, the
// generator a play runs), driven from the core ticker so the game thread is never held while a graph builds: the engine
// builds it on a background task and the generator plays silence until it is set. A job's generator is made only once
// the audio of every Sound Wave its graph plays is in memory (McpMetaSoundRenderAssets.h: a Wave Player whose wave is
// still loading plays silence in its place, so it would start late); until then the job asks for it each tick, never
// waiting. Each tick a render still waiting for its graph generates one callback (never a wait) and a started one
// renders until the tick's slice is spent; a wave not in memory, or a graph that is not set (or, from its first sound,
// that sounds nothing), within 30 s of the batch's start fails it. The output the running batches hold is bounded: a
// batch runs once every batch that came before it runs and its output fits beside theirs in HeldBudget (any size runs
// when nothing else does), and until then it waits, holding no generator and none of its waves' audio. A handler that
// starts a batch returns without replying and answers from Done, in its request's brackets
// (UEngineWireSubsystem::RunLatentReply), as play_sound_measure answers from its ticker. Every generator is ended exactly
// once, and the waves' audio and the batch's share of the budget let go: when its batch ends (rendered, failed or timed
// out), or, for a batch still running or waiting, as the editor exits (FCoreDelegates::OnPreExit), and then Done never
// runs.
namespace McpMetaSoundRender
{
#if MCP_HAS_GRAPH_IR_METASOUND
struct FJob
{
    TStrongObjectPtr<UMetaSoundSource> Sound;
    double SampleRate = 48000.0;
    int32 Channels = 1;          // 1 (Left only) or 2 (Left and Right)
    int32 CallbackFrames = 1024; // frames one generator callback renders
    int32 Frames = 0;            // frames wanted; fewer when the source finishes first
    /** From the source's first sound (each callback dropped while silent, then kept from the sample before its first
     *  non-zero one; a one-shot that finishes silent fails) instead of from the graph's first block. */
    bool bFromFirstSound = false;
    TArray<FAudioParameter> Parameters; // the instance's defaults, as an audio component's, set before its graph builds
    FName IntInput;                     // set to each change's Value before the block that holds its Key (output frame)
    TArray<TPair<int32, int32>> IntChanges;
    FString Label;                      // what its failure says first (none: the failure alone)
    bool bDiscard = false;              // Sound is a probe made for this render: marked garbage once the render ends
    TArray<USoundWave*> Waves;          // Sound Waves it plays besides those its graph names (PlayedWaves): in memory
                                        // before it starts, held until it ends
};

struct FRendered
{
    TArray<float> Left, Right;
};

/** Done gets every job's frames, in order, with Error empty when all rendered, or the first failure's (the batch ends
 *  then, and the other jobs hold what they had). */
using FDone = TFunction<void(TArray<FRendered>&& Rendered, const FString& Error)>;

/** The output the running batches may hold between them before another waits for its turn: 1 GiB of samples. */
constexpr int64 HeldBudget = int64(1) << 30;

/** The output Job's render holds once it runs: a float a frame for each of its channels. */
int64 HeldBytes(const FJob& Job);

/** Whether a batch holding Bytes may run beside running batches holding HeldNow between them: it fits HeldBudget, or
 *  nothing runs (a batch larger than the budget then runs alone). */
bool FitsBudget(int64 HeldNow, int64 Bytes);

/** The batch run now when its turn has come (else once it comes): every job's generator made and begun, or, for a job
 *  whose waves' audio is not in memory yet, on the tick that finds it in; then rendered side by side from the core
 *  ticker. False with OutError (and nothing running, Done never called) when a job has no source, or, for a batch run
 *  now, when a job's source makes no generator or a wave has no audio; a later failure is Done's. */
bool Start(TArray<FJob>&& Jobs, FDone Done, FString& OutError);

/** A transient source to render instead of an asset: its document initialized (a mono one-shot source) and the operator
 *  settings (quality, block and sample rate overrides) of Like when given, so it renders at Like's rates. */
UMetaSoundSource* MakeProbe(const TCHAR* BaseName, const UMetaSoundSource* Like);

/** The rates a source renders at on a device at SampleRate, from its operator settings (quality, block and sample rate
 *  overrides): a render of a probe made like an asset describes the asset only while its rates are the probe's. */
struct FRates
{
    int32 SampleRate = 0;
    int32 BlockFrames = 0;
    bool operator==(const FRates& Other) const { return SampleRate == Other.SampleRate && BlockFrames == Other.BlockFrames; }
    bool operator!=(const FRates& Other) const { return !(*this == Other); }
};
FRates RatesOf(const UMetaSoundSource& Sound, double SampleRate);
#endif
} // namespace McpMetaSoundRender
