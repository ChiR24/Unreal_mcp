// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/McpMetaSoundRender.h"

#if MCP_HAS_GRAPH_IR_METASOUND
#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "HAL/PlatformTime.h"
#include "MetasoundGenerator.h"
#include "Misc/CoreDelegates.h"
#include "Sound/SoundGenerator.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

namespace McpMetaSoundRender
{
namespace
{
constexpr double BuildSeconds = 30.0; // a graph not set by then (or, from its first sound, still silent) fails its batch
constexpr double SliceSeconds = 0.05; // the rendering one tick does at most, so the editor keeps drawing

enum class EStep : uint8
{
    Waiting,  // the graph is not set yet (or sounds nothing yet): its next callback is on the next tick
    Rendered, // a callback's frames are in
    Done,     // every frame wanted is in, or the source finished
    Failed
};

struct FVoice
{
    FJob Job;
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

struct FBatch
{
    TArray<FVoice> Voices;
    FDone Done;
    FTSTicker::FDelegateHandle Ticker;
    double Deadline = 0.0;
    bool bEnded = false;
};

// The batches whose generators run: what the editor's exit ends.
TArray<TSharedRef<FBatch>>& Running()
{
    static TArray<TSharedRef<FBatch>> Batches;
    return Batches;
}

// The one place a generator ends: every begun voice ended and released, once, and the batch off the running list.
void End(const TSharedRef<FBatch>& Batch)
{
    Batch->bEnded = true;
    Running().RemoveSingle(Batch);
    for (FVoice& Voice : Batch->Voices)
    {
        if (Voice.Generator.IsValid())
        {
            Voice.Generator->OnEndGenerate();
            Voice.Graph->RemoveGraphSetCallback(Voice.SetHandle);
            Voice.Graph = nullptr;
            Voice.Generator.Reset();
        }
        if (Voice.Job.bDiscard && Voice.Job.Sound)
        {
            Voice.Job.Sound->MarkAsGarbage();
        }
        Voice.Job.Sound.Reset();
    }
}

// As the editor exits, before the MetaSound modules go: a batch still running is ended and never answers (the editor
// that would carry its reply is closing; the call reads as lost).
void EndAllAtExit()
{
    const TArray<TSharedRef<FBatch>> Batches = Running();
    for (const TSharedRef<FBatch>& Batch : Batches)
    {
        FTSTicker::GetCoreTicker().RemoveTicker(Batch->Ticker);
        End(Batch);
        Batch->Done = nullptr;
    }
}

void Finish(const TSharedRef<FBatch>& Batch, const FString& Error)
{
    End(Batch);
    TArray<FRendered> Rendered;
    for (FVoice& Voice : Batch->Voices)
    {
        Rendered.Add(MoveTemp(Voice.Out));
    }
    const FDone Done = MoveTemp(Batch->Done);
    if (Done)
    {
        Done(MoveTemp(Rendered), Error);
    }
}

FString Unheard(const FJob& Job)
{
    const FString Why = Job.bFromFirstSound ? TEXT("The MetaSound played only silence (its graph did not build, or it makes no sound).") : TEXT("The MetaSound's graph did not build within 30 s.");
    return Job.Label.IsEmpty() ? Why : Job.Label + TEXT(": ") + Why;
}

bool Begin(FVoice& Voice, FString& OutError)
{
    UMetaSoundSource* Sound = Voice.Job.Sound.Get();
    if (!Sound)
    {
        OutError = TEXT("No MetaSound to render.");
        return false;
    }
    FSoundGeneratorInitParams Params;
    Params.AudioDeviceID = GEngine ? GEngine->GetMainAudioDeviceID() : 0;
    Params.SampleRate = float(Voice.Job.SampleRate);
    Params.NumChannels = Voice.Job.Channels;
    Params.NumFramesPerCallback = Voice.Job.CallbackFrames;
    Params.AudioMixerNumOutputFrames = Voice.Job.CallbackFrames;
    static uint64 NextInstance = 0x4D63705265000000ull; // ids of our own, apart from the mixer's sound instances
    Params.InstanceID = ++NextInstance;
    Params.GraphName = Sound->GetName();
    Voice.Generator = Sound->CreateSoundGenerator(Params, TArray<FAudioParameter>(Voice.Job.Parameters));
    if (!Voice.Generator.IsValid())
    {
        OutError = FString::Printf(TEXT("%s made no generator."), *Sound->GetName());
        return false;
    }
    // Every MetaSound source's generator is a Metasound::FMetasoundGenerator; its graph is set on the call that first
    // renders once the build is done, which is then the graph's first block.
    Voice.Graph = static_cast<Metasound::FMetasoundGenerator*>(Voice.Generator.Get());
    const TSharedRef<bool, ESPMode::ThreadSafe> bSet = Voice.bSet;
    Voice.SetHandle = Voice.Graph->AddGraphSetCallback(Metasound::FOnSetGraph::FDelegate::CreateLambda([bSet]() { *bSet = true; }));
    Voice.Buffer.SetNumZeroed(Voice.Job.Channels * Voice.Job.CallbackFrames);
    Voice.Out.Left.Reserve(Voice.Job.Frames);
    Voice.Out.Right.Reserve(Voice.Job.Channels > 1 ? Voice.Job.Frames : 0);
    Voice.Generator->OnBeginGenerate();
    return true;
}

// One generator callback: the requests due set first, then its frames kept from where the render starts.
EStep Advance(FVoice& Voice, FString& OutError)
{
    const FJob& Job = Voice.Job;
    while (Voice.bStarted && Voice.Next < Job.IntChanges.Num() && Job.IntChanges[Voice.Next].Key <= Voice.Out.Left.Num())
    {
        Voice.Graph->SetInputValue<int32>(Job.IntInput, Job.IntChanges[Voice.Next++].Value);
    }
    const bool bWasSet = *Voice.bSet;
    const int32 Made = Voice.Generator->OnGenerateAudio(Voice.Buffer.GetData(), Voice.Buffer.Num());
    if (Made <= 0 || (!Voice.bStarted && Job.bFromFirstSound && Voice.Generator->IsFinished()))
    {
        OutError = Voice.bStarted ? FString() : Unheard(Job);
        return Voice.bStarted ? EStep::Done : EStep::Failed;
    }
    const int32 C = FMath::Max(1, Job.Channels);
    int32 From = 0;
    if (!Voice.bStarted)
    {
        if (Job.bFromFirstSound)
        {
            while (From < Made && Voice.Buffer[From] == 0.f)
            {
                ++From;
            }
            if (From == Made)
            {
                return EStep::Waiting;
            }
            From = FMath::Max(0, From / C - 1) * C; // the frame before the first sound: an envelope's first sample is zero
        }
        else if (!bWasSet && !*Voice.bSet)
        {
            return EStep::Waiting;
        }
        Voice.bStarted = true;
    }
    for (int32 S = From; S + C <= Made && Voice.Out.Left.Num() < Job.Frames; S += C)
    {
        Voice.Out.Left.Add(Voice.Buffer[S]);
        if (C > 1)
        {
            Voice.Out.Right.Add(Voice.Buffer[S + 1]);
        }
    }
    return Voice.Out.Left.Num() >= Job.Frames ? EStep::Done : EStep::Rendered;
}

// Every voice gets at least one callback a tick; a started one renders on until the slice is spent.
bool Tick(const TSharedRef<FBatch>& Batch)
{
    if (Batch->bEnded)
    {
        return false;
    }
    const double Until = FPlatformTime::Seconds() + SliceSeconds;
    bool bAll = true;
    for (FVoice& Voice : Batch->Voices)
    {
        FString Error;
        while (!Voice.bDone)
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
            Finish(Batch, Unheard(Voice.Job));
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

bool Start(TArray<FJob>&& Jobs, FDone Done, FString& OutError)
{
    static bool bHooked = false;
    if (!bHooked)
    {
        bHooked = true;
        FCoreDelegates::OnPreExit.AddStatic(&EndAllAtExit);
    }
    const TSharedRef<FBatch> Batch = MakeShared<FBatch>();
    Batch->Voices.SetNum(Jobs.Num());
    for (int32 I = 0; I < Jobs.Num(); ++I)
    {
        Batch->Voices[I].Job = MoveTemp(Jobs[I]);
        if (!Begin(Batch->Voices[I], OutError))
        {
            End(Batch);
            return false;
        }
    }
    Batch->Done = MoveTemp(Done);
    Batch->Deadline = FPlatformTime::Seconds() + BuildSeconds;
    Running().Add(Batch);
    Batch->Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Batch](float) { return Tick(Batch); }), 0.0f);
    return true;
}

UMetaSoundSource* MakeProbe(const TCHAR* BaseName, const UMetaSoundSource* Like)
{
    UPackage* Transient = GetTransientPackage();
    UMetaSoundSource* Probe = NewObject<UMetaSoundSource>(Transient, MakeUniqueObjectName(Transient, UMetaSoundSource::StaticClass(), FName(BaseName)), RF_Transient);
    // Like's operator settings, by name: an engine whose source lacks one has no such setting to copy.
    static const TCHAR* const Settings[] = {TEXT("QualitySetting"), TEXT("QualitySettingGuid"), TEXT("BlockRateOverride"), TEXT("SampleRateOverride")};
    for (const TCHAR* Setting : Settings)
    {
        if (const FProperty* Property = Like ? UMetaSoundSource::StaticClass()->FindPropertyByName(FName(Setting)) : nullptr)
        {
            Property->CopyCompleteValue_InContainer(Probe, Like);
        }
    }
    TScriptInterface<IMetaSoundDocumentInterface> Document(Probe);
    FMetaSoundFrontendDocumentBuilder Initial(Document);
    Initial.InitDocument();
    return Probe;
}
} // namespace McpMetaSoundRender
#endif
