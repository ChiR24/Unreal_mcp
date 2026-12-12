// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/McpMetaSoundRender.h"

#if MCP_HAS_GRAPH_IR_METASOUND
#include "Containers/Ticker.h"
#include "Domains/Audio/Render/McpMetaSoundBudget.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "HAL/PlatformTime.h"
#include "Misc/CoreDelegates.h"
#include <atomic>

namespace McpMetaSoundRender
{
namespace
{
constexpr double BuildSeconds = 30.0; // a wave not in memory or a graph not set by then (or still silent) fails its batch
constexpr double SliceSeconds = 0.05; // the rendering one tick does at most, so the editor keeps drawing

struct FBatch
{
    TArray<FVoice> Voices;
    FDone Done;
    FTSTicker::FDelegateHandle Ticker;
    FCaller Caller;         // whose batch it is: what it reaches is judged against this caller
    double Deadline = 0.0;
    int64 Bytes = 0;        // the output its renders hold (HeldBytes), taken from the budget while it runs
    bool bRunning = false;  // its turn came: its share of the budget is taken and its voices prepared
    bool bEnded = false;
};

// The batches started and not yet ended, in the order they came: those running, then those waiting for their turn. What
// the editor's exit ends.
TArray<TSharedRef<FBatch>>& Batches()
{
    static TArray<TSharedRef<FBatch>> Started;
    return Started;
}

// What the running batches and the outputs still held take of the budget. An output can go on a worker (a consumer
// that reads it there), so its share is given back atomically.
std::atomic<int64>& Held()
{
    static std::atomic<int64> Bytes{0};
    return Bytes;
}

// The one place a batch ends: every begun voice ended and released, once, its waves' audio let go, and the batch off the
// list. Its share of the budget goes to its output (Finish) or, with no output to hold it, back to the budget here.
void End(const TSharedRef<FBatch>& Batch)
{
    Batch->bEnded = true;
    Batches().RemoveSingle(Batch);
    if (Batch->bRunning)
    {
        Held() -= Batch->Bytes;
        Batch->bRunning = false;
    }
    for (FVoice& Voice : Batch->Voices)
    {
        EndVoice(Voice);
    }
}

// As the editor exits, before the MetaSound modules go: a batch still running or waiting is ended and never answers (the
// editor that would carry its reply is closing; the call reads as lost).
void EndAllAtExit()
{
    const TArray<TSharedRef<FBatch>> Started = Batches();
    for (const TSharedRef<FBatch>& Batch : Started)
    {
        FTSTicker::GetCoreTicker().RemoveTicker(Batch->Ticker);
        End(Batch);
        Batch->Done = nullptr;
    }
}

// The batch's renders handed to Done with its share of the budget, which they hold until the last reference goes, and
// the code of its failure (Error), RENDER_FAILED unless a waiting batch's turn found it reaching what it may not.
void Finish(const TSharedRef<FBatch>& Batch, const FString& Error, const TCHAR* Code = TEXT("RENDER_FAILED"))
{
    const FOutputRef Output = MakeOutput(Batch->bRunning ? Batch->Bytes : 0);
    Output->Code = Error.IsEmpty() ? FString() : FString(Code);
    End(Batch); // gives back the running share: the output took its own above
    for (FVoice& Voice : Batch->Voices)
    {
        Output->Rendered.Add(MoveTemp(Voice.Out));
    }
    const FDone Done = MoveTemp(Batch->Done);
    if (Done)
    {
        Done(Output, Error);
    }
}

// The streamed audio the running batches other than Batch hold, each wave once (Seen: the waves counted, so Batch's own
// count leaves out those they hold already).
FStreamed TakenBeside(const TSharedRef<FBatch>& Batch, TSet<const USoundWave*>& Seen)
{
    FStreamed Taken;
    for (const TSharedRef<FBatch>& Other : Batches())
    {
        Taken += Other != Batch && Other->bRunning ? StreamedOf(Other->Voices, Seen) : FStreamed();
    }
    return Taken;
}

// Whether the batch's turn has come: every batch that came before it runs, and its output fits beside what the running
// batches and the outputs still held take, and its waves' streamed audio beside what the running batches hold.
bool TurnCame(const TSharedRef<FBatch>& Batch)
{
    // Every batch before it runs when the first that does not is this one.
    if (Batches().IndexOfByPredicate([](const TSharedRef<FBatch>& Each) { return !Each->bRunning; }) != Batches().IndexOfByKey(Batch))
    {
        return false;
    }
    TSet<const USoundWave*> Seen;
    const FStreamed Taken = TakenBeside(Batch, Seen);
    return FitsBudget(Held().load(), Batch->Bytes) && FitsStreamCache(Taken, StreamedOf(Batch->Voices, Seen), StreamCache());
}

// The batch runs: its share of the budget taken, and each voice's generator made, or its waves first asked for; false
// with OutError when its waves' streamed audio is more than the cache holds, a wave has no audio or a source makes no
// generator.
bool Run(const TSharedRef<FBatch>& Batch, FString& OutError)
{
    Held() += Batch->Bytes;
    Batch->bRunning = true;
    Batch->Deadline = FPlatformTime::Seconds() + BuildSeconds;
    if (!CacheHolds(Batch->Voices, OutError))
    {
        return false;
    }
    for (FVoice& Voice : Batch->Voices)
    {
        if (!Prepare(Voice, OutError))
        {
            return false;
        }
    }
    return true;
}

// A waiting batch runs once its turn comes. Every voice of a running one gets at least one callback a tick; a started
// one renders on until the slice is spent.
bool Tick(const TSharedRef<FBatch>& Batch)
{
    if (Batch->bEnded)
    {
        return false;
    }
    FString Error;
    if (!Batch->bRunning)
    {
        if (!TurnCame(Batch))
        {
            return true; // it waits, holding no generator and none of its waves' audio
        }
        // Its graphs may have changed while it waited: judged again, as its caller, before anything is rendered; waves
        // it plays now that the running batches leave no room for wait again.
        if (!Admit(Batch->Voices, Batch->Caller, Error))
        {
            Finish(Batch, Error, TEXT("PATH_NOT_PERMITTED"));
            return false;
        }
        if (!TurnCame(Batch))
        {
            return true;
        }
        if (!Run(Batch, Error))
        {
            Finish(Batch, Error);
            return false;
        }
    }
    if (!CacheHolds(Batch->Voices, Error)) // counted again each round: a wave still being built is counted once built
    {
        Finish(Batch, Error);
        return false;
    }
    const double Until = FPlatformTime::Seconds() + SliceSeconds;
    bool bAll = true;
    for (FVoice& Voice : Batch->Voices)
    {
        if (!Voice.Generator.IsValid() && !Prepare(Voice, Error))
        {
            Finish(Batch, Error);
            return false;
        }
        while (Voice.Generator.IsValid() && !Voice.bDone)
        {
            const EStep Step = Advance(Voice, Error);
            if (Step == EStep::Failed)
            {
                Finish(Batch, Error);
                return false;
            }
            Voice.bDone = Step == EStep::Done;
            if (Step == EStep::Waiting || FPlatformTime::Seconds() > Until)
            {
                break;
            }
        }
        if (!Voice.bDone && !Voice.bStarted && FPlatformTime::Seconds() > Batch->Deadline)
        {
            TSet<const USoundWave*> Seen;
            Finish(Batch, Unstarted(Voice) + StreamCacheShared(Voice, TakenBeside(Batch, Seen), StreamCache()));
            return false;
        }
        bAll = bAll && Voice.bDone;
    }
    if (bAll)
    {
        Finish(Batch, FString());
    }
    return !bAll;
}
} // namespace

FOutput::~FOutput()
{
    Held() -= Bytes;
}

FOutputRef MakeOutput(int64 Bytes)
{
    Held() += Bytes;
    return FOutputRef(new FOutput(Bytes));
}

int64 HeldNow()
{
    return Held().load();
}

FCaller CallerNow()
{
    const FMcpCapabilityPrincipal* Active = McpCapabilityPrincipal::ActiveRequestPrincipal();
    return Active ? MakeShared<const FMcpCapabilityPrincipal, ESPMode::ThreadSafe>(*Active) : FCaller();
}

bool Start(TArray<FJob>&& Jobs, FDone Done, const FCaller& Caller, FString& OutError, FString& OutCode)
{
    static bool bHooked = false;
    if (!bHooked)
    {
        bHooked = true;
        FCoreDelegates::OnPreExit.AddStatic(&EndAllAtExit);
    }
    const TSharedRef<FBatch> Batch = MakeShared<FBatch>();
    Batch->Caller = Caller;
    Batch->Voices.SetNum(Jobs.Num());
    OutCode = TEXT("RENDER_FAILED");
    for (int32 I = 0; I < Jobs.Num(); ++I)
    {
        FVoice& Voice = Batch->Voices[I];
        Voice.Job = MoveTemp(Jobs[I]);
        Batch->Bytes += HeldBytes(Voice.Job);
        if (!Voice.Job.Sound)
        {
            OutError = TEXT("No MetaSound to render.");
            End(Batch);
            return false;
        }
    }
    if (!Admit(Batch->Voices, Batch->Caller, OutError))
    {
        OutCode = TEXT("PATH_NOT_PERMITTED");
        End(Batch);
        return false;
    }
    Batches().Add(Batch);
    if (TurnCame(Batch) && !Run(Batch, OutError))
    {
        End(Batch);
        return false;
    }
    Batch->Done = MoveTemp(Done);
    Batch->Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Batch](float) { return Tick(Batch); }), 0.0f);
    return true;
}
} // namespace McpMetaSoundRender
#endif
