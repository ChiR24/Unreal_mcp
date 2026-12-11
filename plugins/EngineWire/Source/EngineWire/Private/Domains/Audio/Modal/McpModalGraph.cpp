// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Modal/McpModalGraph.h"

#if MCP_HAS_GRAPH_IR_METASOUND
#include "Domains/Audio/McpMetaSoundWriter.h"
#include "DSP/Filter.h"
#include "Editor.h"
#include "HAL/PlatformProcess.h"
#include "Sound/SoundGenerator.h"

namespace McpModalGraph
{
namespace
{
// The interface's vertices (SourceInterface, SourceOneShotInterface, OutputFormatMonoInterface).
const FName OnPlay(TEXT("UE.Source.OnPlay"));
const FName OnFinished(TEXT("UE.Source.OneShot.OnFinished"));
const FName MonoOut(TEXT("UE.OutputFormat.Mono.Audio:0"));
} // namespace

bool Write(UMetaSoundSource& Sound, const McpModalSynth::FBank& Bank, FString& OutError)
{
    TScriptInterface<IMetaSoundDocumentInterface> Document(&Sound);
    MCP_METASOUND_BUILDER(Builder, Document);
    Sound.Modify();
    FMcpMetaSoundWriter W{Builder, OutError};
    // Every node but the interface's goes: a recompile replaces the bank, it does not grow a second one.
    W.RemoveAuthoredNodes(Document->GetConstDocument());
    const FMetasoundFrontendNode* Play = Builder.FindGraphInputNode(OnPlay);
    const FMetasoundFrontendNode* Finished = Builder.FindGraphOutputNode(OnFinished);
    const FMetasoundFrontendNode* Out = Builder.FindGraphOutputNode(MonoOut);
    if (!Play || !Finished || !Out)
    {
        OutError = TEXT("The MetaSound is not a mono one-shot source (On Play, On Finished and a mono output).");
        MCP_METASOUND_FINISH(Builder);
        return false;
    }
    const FGuid PlayId = Play->GetID(), FinishedId = Finished->GetID(), OutId = Out->GetID();
    const FName PlayPin = Play->Interface.Outputs[0].Name, FinishedPin = Finished->Interface.Inputs[0].Name, OutPin = Out->Interface.Inputs[0].Name;
    bool bOk = true;
    const FGuid Pulse = W.Add(TEXT("AD Envelope"), TEXT("AD Envelope"), TEXT("Audio"), FVector2D(200, 0));
    bOk = Pulse.IsValid() && W.Default(Pulse, TEXT("Attack Time"), float(0.5 * Bank.ContactS)) && W.Default(Pulse, TEXT("Decay Time"), float(0.5 * Bank.ContactS)) &&
          W.Connect(PlayId, PlayPin, Pulse, TEXT("Trigger"));
    const FGuid Delay = bOk ? W.Add(TEXT("UE"), TEXT("Trigger Delay"), TEXT(""), FVector2D(200, -200)) : FGuid();
    bOk = bOk && Delay.IsValid() && W.Default(Delay, TEXT("Delay Time"), float(Bank.Seconds)) && W.Connect(PlayId, PlayPin, Delay, TEXT("In")) &&
          W.Connect(Delay, TEXT("Out"), FinishedId, FinishedPin);
    FGuid Sum;
    for (int32 I = 0; bOk && I < Bank.Resonators.Num(); ++I)
    {
        const McpModalSynth::FResonator& Mode = Bank.Resonators[I];
        const double Y = 160.0 * I;
        const FGuid Filter = W.Add(TEXT("UE"), TEXT("Biquad Filter"), TEXT("Audio"), FVector2D(500, Y));
        bOk = Filter.IsValid() && W.Default(Filter, TEXT("Type"), int32(Audio::EBiquadFilter::Bandpass)) && W.Default(Filter, TEXT("Cutoff Frequency"), Mode.Hz) &&
              W.Default(Filter, TEXT("Bandwidth"), Mode.Bandwidth) && W.Connect(Pulse, TEXT("Out Envelope"), Filter, TEXT("In"));
        const FGuid Gain = bOk ? W.Add(TEXT("UE"), TEXT("Multiply"), TEXT("Audio by Float"), FVector2D(800, Y)) : FGuid();
        bOk = bOk && Gain.IsValid() && W.Default(Gain, TEXT("AdditionalOperands"), Mode.Gain) && W.Connect(Filter, TEXT("Out"), Gain, TEXT("PrimaryOperand"));
        if (!bOk)
        {
            break;
        }
        if (!Sum.IsValid())
        {
            Sum = Gain;
            continue;
        }
        const FGuid Add = W.Add(TEXT("UE"), TEXT("Add"), TEXT("Audio"), FVector2D(1100, Y));
        bOk = Add.IsValid() && W.Connect(Sum, TEXT("Out"), Add, TEXT("PrimaryOperand")) && W.Connect(Gain, TEXT("Out"), Add, TEXT("AdditionalOperands"));
        Sum = Add;
    }
    bOk = bOk && Sum.IsValid() && W.Connect(Sum, TEXT("Out"), OutId, OutPin);
    MCP_METASOUND_FINISH(Builder);
    if (!bOk)
    {
        return false; // the caller takes the step back: a part-built bank is neither marked to save nor registered
    }
    Sound.MarkPackageDirty();
#if __has_include("MetasoundEditorSubsystem.h")
    // A MetaSound plays the graph the frontend registered: register the new one, as the MetaSound editor does.
    if (UMetaSoundEditorSubsystem* Editor = GEditor ? GEditor->GetEditorSubsystem<UMetaSoundEditorSubsystem>() : nullptr)
    {
        Editor->RegisterGraphWithFrontend(Sound);
    }
#endif
    return true;
}

bool Render(UMetaSoundSource& Sound, double SampleRate, double Seconds, TArray<float>& Out, FString& OutError)
{
    Out.Reset();
    FSoundGeneratorInitParams Params;
    Params.AudioDeviceID = GEngine ? GEngine->GetMainAudioDeviceID() : 0;
    Params.SampleRate = float(SampleRate);
    Params.NumChannels = 1;
    Params.NumFramesPerCallback = 1024;
    Params.AudioMixerNumOutputFrames = 1024;
    static uint64 NextInstance = 0x4D6F64616C000000ull; // ids of our own, apart from the mixer's sound instances
    Params.InstanceID = ++NextInstance;
    Params.GraphName = Sound.GetName();
    ISoundGeneratorPtr Generator = Sound.CreateSoundGenerator(Params, TArray<FAudioParameter>());
    if (!Generator.IsValid())
    {
        OutError = TEXT("The MetaSound made no generator.");
        return false;
    }
    const int32 Wanted = FMath::CeilToInt(Seconds * SampleRate);
    TArray<float> Block;
    Block.SetNumZeroed(1024);
    const double Deadline = FPlatformTime::Seconds() + 30.0;
    bool bStarted = false;
    Generator->OnBeginGenerate();
    while (Out.Num() < Wanted)
    {
        const int32 Made = Generator->OnGenerateAudio(Block.GetData(), Block.Num());
        if (Made <= 0 || (Generator->IsFinished() && !bStarted))
        {
            break;
        }
        int32 From = 0;
        if (!bStarted)
        {
            // The graph builds on a task: the generator plays silence until it is ready, and On Play fires then.
            while (From < Made && Block[From] == 0.f)
            {
                ++From;
            }
            if (From == Made)
            {
                if (FPlatformTime::Seconds() > Deadline)
                {
                    break;
                }
                FPlatformProcess::Sleep(0.002f);
                continue;
            }
            bStarted = true;
            From = FMath::Max(0, From - 1); // the envelope's first sample is zero
        }
        Out.Append(Block.GetData() + From, FMath::Min(Made - From, Wanted - Out.Num()));
    }
    Generator->OnEndGenerate();
    if (!bStarted)
    {
        OutError = TEXT("The MetaSound played only silence (its graph did not build, or it makes no sound).");
        return false;
    }
    return true;
}
} // namespace McpModalGraph
#endif
