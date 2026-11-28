// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Modal/McpModalGraph.h"

#if MCP_HAS_GRAPH_IR_METASOUND
#include "Domains/AudioAuthoring/McpAudioAuthoringPrivate.h"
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

struct FWriter
{
    FMetaSoundFrontendDocumentBuilder& Builder;
    FString& Error;

    // A registered class at its highest major version (the Biquad Filter is at 2 where others are at 1).
    FGuid Add(const TCHAR* Namespace, const TCHAR* Name, const TCHAR* Variant, const FVector2D& At)
    {
        const FMetasoundFrontendClassName ClassName{FName(Namespace), FName(Name), FName(Variant)};
        int32 Major = 1;
#if MCP_HAS_METASOUND_SEARCH_ENGINE
        FMetasoundFrontendClass Highest;
        if (Metasound::Frontend::ISearchEngine::Get().FindClassWithHighestVersion(ClassName, Highest))
        {
            Major = Highest.Metadata.GetVersion().Major;
        }
#endif
        const FMetasoundFrontendNode* Node = Builder.AddNodeByClassName(ClassName, Major);
        if (!Node)
        {
            Error = FString::Printf(TEXT("The MetaSound node class %s.%s.%s is not registered."), Namespace, Name, Variant);
            return FGuid();
        }
        Builder.SetNodeLocation(Node->GetID(), At);
        return Node->GetID();
    }

    template <typename T>
    bool Default(const FGuid& Node, const TCHAR* Input, T Value)
    {
        const FMetasoundFrontendVertex* Vertex = Builder.FindNodeInput(Node, FName(Input));
        FMetasoundFrontendLiteral Literal;
        Literal.Set(Value);
        if (!Vertex || !Builder.SetNodeInputDefault(Node, Vertex->VertexID, Literal))
        {
            Error = FString::Printf(TEXT("Could not set %s."), Input);
            return false;
        }
        return true;
    }

    bool Connect(const FGuid& From, FName Output, const FGuid& To, FName Input)
    {
        const FMetasoundFrontendVertex* Out = Builder.FindNodeOutput(From, Output);
        const FMetasoundFrontendVertex* In = Builder.FindNodeInput(To, Input);
        FMetasoundFrontendEdge Edge;
        Edge.FromNodeID = From;
        Edge.ToNodeID = To;
        Edge.FromVertexID = Out ? Out->VertexID : FGuid();
        Edge.ToVertexID = In ? In->VertexID : FGuid();
        if (!Out || !In || !Builder.CanAddEdge(Edge))
        {
            Error = FString::Printf(TEXT("Could not connect %s to %s."), *Output.ToString(), *Input.ToString());
            return false;
        }
        Builder.AddEdge(MoveTemp(Edge));
        return true;
    }
};
} // namespace

bool Write(UMetaSoundSource& Sound, const McpModalSynth::FBank& Bank, FString& OutError)
{
    TScriptInterface<IMetaSoundDocumentInterface> Document(&Sound);
    MCP_METASOUND_BUILDER(Builder, Document);
    Sound.Modify();
    // Every node but the interface's goes: a recompile replaces the bank, it does not grow a second one.
    {
        const FMetasoundFrontendDocument& Doc = Document->GetConstDocument();
        TArray<FGuid> Old;
        for (const FMetasoundFrontendNode& Node : Doc.RootGraph.GetConstDefaultGraph().Nodes)
        {
            const FMetasoundFrontendClass* Class = Doc.Dependencies.FindByPredicate([&](const FMetasoundFrontendClass& Each) { return Each.ID == Node.ClassID; });
            const EMetasoundFrontendClassType Type = Class ? Class->Metadata.GetType() : EMetasoundFrontendClassType::External;
            if (Type != EMetasoundFrontendClassType::Input && Type != EMetasoundFrontendClassType::Output)
            {
                Old.Add(Node.GetID());
            }
        }
        for (const FGuid& Id : Old)
        {
            Builder.RemoveNode(Id);
        }
    }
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
    FWriter W{Builder, OutError};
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
    Sound.MarkPackageDirty();
#if __has_include("MetasoundEditorSubsystem.h")
    // A MetaSound plays the graph the frontend registered: register the new one, as the MetaSound editor does.
    if (UMetaSoundEditorSubsystem* Editor = GEditor ? GEditor->GetEditorSubsystem<UMetaSoundEditorSubsystem>() : nullptr)
    {
        Editor->RegisterGraphWithFrontend(Sound);
    }
#endif
    return bOk;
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
