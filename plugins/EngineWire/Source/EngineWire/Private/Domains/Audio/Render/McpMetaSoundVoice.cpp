// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Render/McpMetaSoundVoice.h"

#if MCP_HAS_GRAPH_IR_METASOUND
#include "Engine/Engine.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "MetasoundGenerator.h"

namespace McpMetaSoundRender
{
namespace
{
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
    // As the engine does before it plays a sound: one nobody has played since the editor started has no graph registered
    // yet, so a healthy sound was reported as one that makes no generator.
    Sound->InitResources();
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
} // namespace

bool Admit(TArray<FVoice>& Voices, const FCaller& Caller, FString& OutError)
{
    const McpCapabilityPrincipal::FActiveRequestScope AsCaller(Caller.Get());
    for (FVoice& Voice : Voices)
    {
        if (!Reachable(Voice.Job))
        {
            const FString Why = TEXT("The render plays a MetaSound, or an asset its graph references, outside the paths this caller may use; nothing was rendered.");
            OutError = Voice.Job.Label.IsEmpty() ? Why : Voice.Job.Label + TEXT(": ") + Why;
            return false;
        }
        Voice.Audio = WaveAudio(PlayedWaves(Voice.Job));
    }
    return true;
}

FString Unstarted(const FVoice& Voice)
{
    const FJob& Job = Voice.Job;
    const FString Why = !Voice.Generator.IsValid() ? WavesMissing(Voice.Audio)
                        : Job.bFromFirstSound      ? TEXT("The MetaSound played only silence (its graph did not build, or it makes no sound).")
                                                   : TEXT("The MetaSound's graph did not build within 30 s.");
    return Job.Label.IsEmpty() ? Why : Job.Label + TEXT(": ") + Why;
}

FString Stopped(const FVoice& Voice)
{
    const FJob& Job = Voice.Job;
    const FString Why = FString::Printf(TEXT("The MetaSound stopped after %d of the %d frames asked (its generator %s)."), Voice.Out.Left.Num(), Job.Frames,
                                        Voice.Generator->IsFinished() ? TEXT("finished") : TEXT("gave no more"));
    return Job.Label.IsEmpty() ? Why : Job.Label + TEXT(": ") + Why;
}

bool Prepare(FVoice& Voice, FString& OutError)
{
    const EWavesIn In = AskWaves(Voice.Audio, OutError);
    return In == EWavesIn::Waiting || (In == EWavesIn::In && Begin(Voice, OutError));
}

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
        // A one-shot that finished has played all it holds; any other render that stops here is cut short.
        if (Voice.bStarted && Job.bOneShot && Voice.Generator->IsFinished())
        {
            return EStep::Done;
        }
        OutError = Voice.bStarted ? Stopped(Voice) : Unstarted(Voice);
        return EStep::Failed;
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

void EndVoice(FVoice& Voice)
{
    if (Voice.Generator.IsValid())
    {
        Voice.Generator->OnEndGenerate();
        Voice.Graph->RemoveGraphSetCallback(Voice.SetHandle);
        Voice.Graph = nullptr;
        Voice.Generator.Reset();
    }
    Voice.Audio.Reset();
    if (Voice.Job.bDiscard && Voice.Job.Sound)
    {
        Voice.Job.Sound->MarkAsGarbage();
    }
    Voice.Job.Sound.Reset();
}
} // namespace McpMetaSoundRender
#endif
