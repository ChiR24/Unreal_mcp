// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "AudioParameter.h"
#include "Domains/AssetWorkflow/GraphIr/McpGraphIrMetaSound.h"
#include "UObject/StrongObjectPtr.h"

class UMetaSoundSource;
class USoundWave;
struct FMcpCapabilityPrincipal;

// MetaSound sources played offline through the engine's own generator (UMetaSoundSource::CreateSoundGenerator, the
// generator a play runs), driven from the core ticker so the game thread is never held while a graph builds: the engine
// builds it on a background task and the generator plays silence until it is set. A job's generator is made only once
// the audio of every Sound Wave its graph plays is in memory (McpMetaSoundRenderAssets.h: a Wave Player whose wave is
// still loading plays silence in its place, so it would start late); until then the job asks for it each tick, never
// waiting. Each tick a render still waiting for its graph generates one callback (never a wait) and a started one
// renders until the tick's slice is spent; a wave not in memory, or a graph that is not set (or, from its first sound,
// that sounds nothing), within 30 s of the batch's start fails it. The output renders hold is bounded: a batch runs
// once every batch that came before it runs and its output fits in HeldBudget beside what the running batches and the
// outputs still held take (any size runs when nothing else holds any), and its waves' streamed audio fits the audio
// stream cache beside the running batches' (Render/McpMetaSoundBudget.h), and until then it waits, holding no
// generator and none of its waves' audio. A batch's share of the budget goes with its renders to Done (FOutput) and is given back
// only when the last reference to them goes, so a reply deferred behind another request (RunLatentReply) or read on a
// worker still counts against the budget. A handler that starts a batch returns without replying and answers from
// Done, in its request's brackets (UEngineWireSubsystem::RunLatentReply), as play_sound_measure answers from its ticker.
// Every generator is ended exactly once, and the waves' audio let go: when its batch ends (rendered, failed or timed
// out), or, for a batch still running or waiting, as the editor exits (FCoreDelegates::OnPreExit), and then Done never
// runs (and the batch's share is given back then). A batch is judged against its caller (the principal of the request
// that asked for it, captured while that request's handler ran): what every job reaches (Reachable) when it starts, and
// again, with its waves taken anew, when a batch that waited for its turn runs, whichever request is active then.
namespace McpMetaSoundRender
{
#if MCP_HAS_GRAPH_IR_METASOUND
struct FJob
{
    TStrongObjectPtr<UMetaSoundSource> Sound;
    double SampleRate = 48000.0;
    int32 Channels = 1;          // 1 (Left only) or 2 (Left and Right)
    int32 CallbackFrames = 1024; // frames one generator callback renders
    int32 Frames = 0;            // frames wanted: a render that stops before them fails, naming the frames it made,
                                 // unless bOneShot and the source finished
    bool bOneShot = false;       // a one-shot source: its render ends where the source finishes (On Finished)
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

/** A batch's renders, every job's frames in order, holding the batch's share of HeldBudget: the share is given back when
 *  the last reference to the output goes (on any thread), never before, so the budget counts the samples for as long as
 *  any consumer holds them. A consumer that moves samples out of Rendered keeps the output as long as it keeps them,
 *  and lets it go once it has read them (a batch it starts meanwhile waits for the budget the output still takes). */
class FOutput
{
public:
    TArray<FRendered> Rendered;
    /** With a failure, its code for the reply: PATH_NOT_PERMITTED for a batch whose turn found it reaching what its
     *  caller may not (as Start refuses one run at once), else RENDER_FAILED; empty when every job rendered. */
    FString Code;
    ~FOutput();
    FOutput(const FOutput&) = delete;
    FOutput& operator=(const FOutput&) = delete;

private:
    friend TSharedRef<FOutput, ESPMode::ThreadSafe> MakeOutput(int64 Bytes);
    explicit FOutput(int64 InBytes) : Bytes(InBytes) {}
    int64 Bytes = 0;
};
using FOutputRef = TSharedRef<FOutput, ESPMode::ThreadSafe>;

/** An output holding Bytes of the budget, taken from it now (a running batch's share passes to its output this way). */
FOutputRef MakeOutput(int64 Bytes);

/** Done gets the output, with Error empty when every job rendered, or the first failure's (the batch ends then, and the
 *  other jobs hold what they had), whose code the output carries (FOutput::Code). */
using FDone = TFunction<void(const FOutputRef& Output, const FString& Error)>;

/** The output the running batches and the outputs still held may take between them before another batch waits for its
 *  turn: 1 GiB of samples. */
constexpr int64 HeldBudget = int64(1) << 30;

/** What the running batches and the outputs still held take of HeldBudget now. */
int64 HeldNow();

/** The output Job's render holds once it runs: a float a frame for each of its channels. */
int64 HeldBytes(const FJob& Job);

/** Whether a batch holding Bytes may run beside what the running batches and held outputs take (Taken): it fits
 *  HeldBudget, or nothing is held (a batch larger than the budget then runs alone). */
bool FitsBudget(int64 Taken, int64 Bytes);

/** Whose a batch is: the principal of the request that asked for it, null for a request the gate never saw (nothing
 *  restricts it). Captured while its handler runs (CallerNow), so a batch started later, from a ticker (the next pass
 *  of a compile), is judged against that caller and not against whichever request is active then, or none. */
using FCaller = TSharedPtr<const FMcpCapabilityPrincipal, ESPMode::ThreadSafe>;
FCaller CallerNow();

/** The batch run now when its turn has come (else once it comes): every job's generator made and begun, or, for a job
 *  whose waves' audio is not in memory yet, on the tick that finds it in; then rendered side by side from the core
 *  ticker. False with OutError and OutCode (and nothing running, Done never called) when a job has no source
 *  (RENDER_FAILED), reaches something Caller may not (PATH_NOT_PERMITTED; Reachable, McpMetaSoundRenderAssets.h), or,
 *  for a batch run now, makes no generator, plays a wave that has no audio, or plays waves whose streamed audio the
 *  stream cache cannot hold at once (RENDER_FAILED); a later failure is Done's, with its code in the output, a batch
 *  whose graph reaches what Caller may not by the time its turn comes among them (PATH_NOT_PERMITTED). */
bool Start(TArray<FJob>&& Jobs, FDone Done, const FCaller& Caller, FString& OutError, FString& OutCode);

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
