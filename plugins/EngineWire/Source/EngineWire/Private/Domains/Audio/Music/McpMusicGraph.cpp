// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Music/McpMusicGraph.h"

#if MCP_HAS_GRAPH_IR_METASOUND
#include "Domains/Audio/Music/McpMusicGraphParts.h"
#include "Domains/Audio/McpMetaSoundWriter.h"
#include "Editor.h"
#include "HAL/PlatformProcess.h"
#include "Interfaces/MetasoundFrontendSourceInterface.h"
#include "Interfaces/MetasoundOutputFormatInterfaces.h"
#include "MetasoundGenerator.h"
#include "Sound/SoundGenerator.h"
#include "Sound/SoundWave.h"

namespace McpMusicGraph
{
int32 BlockFrames(const UMetaSoundSource& Sound, double SampleRate)
{
    return Sound.GetOperatorSettings(Metasound::FSampleRate(SampleRate)).GetNumFramesPerBlock();
}

bool Write(UMetaSoundSource& Sound, const McpMusicScore::FScore& Score, FString& OutError)
{
    TScriptInterface<IMetaSoundDocumentInterface> Document(&Sound);
    MCP_METASOUND_BUILDER(Builder, Document);
    Sound.Modify();
    if (!MakeLoopingStereo(Builder, Document, Sound, OutError))
    {
        MCP_METASOUND_FINISH(Builder);
        return false;
    }
    FMcpMetaSoundWriter W{Builder, OutError};
    W.RemoveAuthoredNodes(Document->GetConstDocument());
    if (!Builder.FindGraphInputNode(StateInput))
    {
        FMetasoundFrontendClassInput Input;
        Input.Name = StateInput;
        Input.TypeName = FName(TEXT("Int32"));
        Input.VertexID = FGuid::NewGuid();
        Input.NodeID = FGuid::NewGuid();
        Input.AccessType = EMetasoundFrontendVertexAccessType::Reference;
#if MCP_HAS_METASOUND_CLASS_INPUT_PAGE_DEFAULTS
        FMetasoundFrontendLiteral First;
        First.Set(int32(Score.Initial));
        Input.InitDefault(MoveTemp(First));
#endif
        if (!Builder.AddGraphInput(Input))
        {
            OutError = TEXT("Could not add the State input.");
            MCP_METASOUND_FINISH(Builder);
            return false;
        }
    }
    {
        FMetasoundFrontendLiteral Initial;
        Initial.Set(int32(Score.Initial));
        Builder.SetGraphInputDefault(StateInput, Initial);
    }
    const FMetasoundFrontendNode* Play = Builder.FindGraphInputNode(OnPlay);
    const FMetasoundFrontendNode* State = Builder.FindGraphInputNode(StateInput);
    const FMetasoundFrontendNode* Left = Builder.FindGraphOutputNode(LeftOut);
    const FMetasoundFrontendNode* Right = Builder.FindGraphOutputNode(RightOut);
    if (!Play || !State || !Left || !Right)
    {
        OutError = TEXT("The MetaSound lacks On Play, the State input or a stereo output.");
        MCP_METASOUND_FINISH(Builder);
        return false;
    }
    const FGuid PlayId = Play->GetID(), StateId = State->GetID(), LeftId = Left->GetID(), RightId = Right->GetID();
    const FName PlayPin = Play->Interface.Outputs[0].Name, StatePin = State->Interface.Outputs[0].Name;
    const FName LeftPin = Left->Interface.Inputs[0].Name, RightPin = Right->Interface.Inputs[0].Name;
    const double SR = Score.SampleRate;

    const FGuid Clock = W.Add(TEXT("UE"), TEXT("TriggerRepeat"), TEXT(""), FVector2D(200, -300));
    bool bOk = Clock.IsValid() && W.Default(Clock, TEXT("Period"), float(Score.QuantumSeconds())) && W.Connect(PlayId, PlayPin, Clock, TEXT("Start"));
    FGuid SumL, SumR;
    for (int32 I = 0; bOk && I < Score.Stems.Num(); ++I)
    {
        const McpMusicScore::FStem& Stem = Score.Stems[I];
        const double Y = 300.0 * I;
        const FGuid Wave = AddStemPlayer(W, Stem, SR, FVector2D(500, Y), PlayId, PlayPin);
        bOk = Wave.IsValid();
        TArray<float> Gains;
        for (const McpMusicScore::FState& Each : Score.States)
        {
            Gains.Add(float(Each.Gains.IsValidIndex(I) ? Each.Gains[I] : 0.0));
        }
        const FGuid Get = bOk ? W.Add(TEXT("Array"), TEXT("Get"), TEXT("Float:Array"), FVector2D(500, Y + 150)) : FGuid();
        bOk = bOk && Get.IsValid() && W.Default(Get, TEXT("Array"), Gains) && W.Connect(Clock, TEXT("RepeatOut"), Get, TEXT("Trigger")) && W.Connect(StateId, StatePin, Get, TEXT("Index"));
        const FGuid Fade = bOk ? W.Add(TEXT("UE"), TEXT("InterpTo"), TEXT("Audio"), FVector2D(800, Y + 150)) : FGuid();
        bOk = bOk && Fade.IsValid() && W.Default(Fade, TEXT("Interp Time"), float(Score.FadeSeconds())) && W.Connect(Get, TEXT("Element"), Fade, TEXT("Target"));
        for (int32 Channel = 0; bOk && Channel < 2; ++Channel)
        {
            const FGuid Gain = W.Add(TEXT("UE"), TEXT("Multiply"), TEXT("Audio by Float"), FVector2D(1100, Y + 100 * Channel));
            bOk = Gain.IsValid() && W.Connect(Wave, Channel == 0 ? TEXT("Out Left") : TEXT("Out Right"), Gain, TEXT("PrimaryOperand")) && W.Connect(Fade, TEXT("Value"), Gain, TEXT("AdditionalOperands"));
            FGuid& Sum = Channel == 0 ? SumL : SumR;
            if (!bOk)
            {
                break;
            }
            if (!Sum.IsValid())
            {
                Sum = Gain;
                continue;
            }
            const FGuid Add = W.Add(TEXT("UE"), TEXT("Add"), TEXT("Audio"), FVector2D(1400, Y + 100 * Channel));
            bOk = Add.IsValid() && W.Connect(Sum, TEXT("Out"), Add, TEXT("PrimaryOperand")) && W.Connect(Gain, TEXT("Out"), Add, TEXT("AdditionalOperands"));
            Sum = Add;
        }
    }
    bOk = bOk && SumL.IsValid() && W.Connect(SumL, TEXT("Out"), LeftId, LeftPin) && W.Connect(SumR, TEXT("Out"), RightId, RightPin);
    MCP_METASOUND_FINISH(Builder);
    if (!bOk)
    {
        return false; // the caller takes the step back: a part-built graph is neither marked to save nor registered
    }
    Sound.MarkPackageDirty();
    Register(Sound);
    return true;
}

bool Render(UMetaSoundSource& Sound, double SampleRate, int32 Frames, const TArray<McpMusicCheck::FRequest>& Requests, TArray<float>& OutLeft, TArray<float>& OutRight, FString& OutError,
            const TArray<FAudioParameter>& Parameters)
{
    OutLeft.Reset();
    OutRight.Reset();
    const int32 Block = BlockFrames(Sound, SampleRate);
    FSoundGeneratorInitParams Params;
    Params.AudioDeviceID = GEngine ? GEngine->GetMainAudioDeviceID() : 0;
    Params.SampleRate = float(SampleRate);
    Params.NumChannels = 2;
    Params.NumFramesPerCallback = Block;
    Params.AudioMixerNumOutputFrames = Block;
    static uint64 NextInstance = 0x4D75736963000000ull; // ids of our own, apart from the mixer's sound instances
    Params.InstanceID = ++NextInstance;
    Params.GraphName = Sound.GetName();
    ISoundGeneratorPtr Generator = Sound.CreateSoundGenerator(Params, TArray<FAudioParameter>(Parameters));
    if (!Generator.IsValid())
    {
        OutError = TEXT("The MetaSound made no generator.");
        return false;
    }
    // Every MetaSound source's generator is a Metasound::FMetasoundGenerator; its graph is set on the call that
    // first renders it (the build runs on a task), which is then the graph's first block.
    Metasound::FMetasoundGenerator* Graph = static_cast<Metasound::FMetasoundGenerator*>(Generator.Get());
    TSharedRef<bool, ESPMode::ThreadSafe> bSet = MakeShared<bool, ESPMode::ThreadSafe>(false);
    const FDelegateHandle Handle = Graph->AddGraphSetCallback(Metasound::FOnSetGraph::FDelegate::CreateLambda([bSet]() { *bSet = true; }));
    TArray<float> Interleaved;
    Interleaved.SetNumZeroed(2 * Block);
    OutLeft.Reserve(Frames);
    OutRight.Reserve(Frames);
    const double Deadline = FPlatformTime::Seconds() + 30.0;
    bool bStarted = false;
    int32 Next = 0;
    Generator->OnBeginGenerate();
    while (OutLeft.Num() < Frames)
    {
        if (bStarted)
        {
            while (Next < Requests.Num() && Requests[Next].Frame <= OutLeft.Num())
            {
                Graph->SetInputValue<int32>(StateInput, Requests[Next++].State);
            }
        }
        const bool bWasSet = *bSet;
        const int32 Made = Generator->OnGenerateAudio(Interleaved.GetData(), Interleaved.Num());
        if (Made <= 0)
        {
            break;
        }
        if (!bWasSet && !*bSet)
        {
            if (FPlatformTime::Seconds() > Deadline)
            {
                break;
            }
            FPlatformProcess::Sleep(0.002f);
            continue;
        }
        bStarted = true;
        for (int32 F = 0; F < Made / 2 && OutLeft.Num() < Frames; ++F)
        {
            OutLeft.Add(Interleaved[2 * F]);
            OutRight.Add(Interleaved[2 * F + 1]);
        }
    }
    Generator->OnEndGenerate();
    Graph->RemoveGraphSetCallback(Handle);
    if (!bStarted)
    {
        OutError = TEXT("The MetaSound's graph did not build within 30 s.");
        return false;
    }
    return true;
}

bool DecodeAsPlayed(McpMusicScore::FStem& Stem, int32 Frames, FString& OutError)
{
    if (!Stem.Wave)
    {
        OutError = FString::Printf(TEXT("%s has no wave to decode."), *Stem.Path);
        return false;
    }
    // A transient probe: the stem alone through a Wave Player set as the plan sets it (start, loop), straight to the
    // outputs, rendered by the same generator as the score; what comes out is what the score's Wave Player plays,
    // codec and loop seams included.
    UMetaSoundSource* Probe = NewObject<UMetaSoundSource>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UMetaSoundSource::StaticClass(), TEXT("MusicStemProbe")),
                                                          RF_Transient);
    TScriptInterface<IMetaSoundDocumentInterface> Document(Probe);
    bool bOk = false;
    {
        FMetaSoundFrontendDocumentBuilder Initial(Document);
        Initial.InitDocument();
    }
    {
        MCP_METASOUND_BUILDER(Builder, Document);
        bOk = MakeLoopingStereo(Builder, Document, *Probe, OutError);
        FMcpMetaSoundWriter W{Builder, OutError};
        const FMetasoundFrontendNode* Play = bOk ? Builder.FindGraphInputNode(OnPlay) : nullptr;
        const FMetasoundFrontendNode* Left = bOk ? Builder.FindGraphOutputNode(LeftOut) : nullptr;
        const FMetasoundFrontendNode* Right = bOk ? Builder.FindGraphOutputNode(RightOut) : nullptr;
        bOk = Play && Left && Right;
        if (bOk)
        {
            const FGuid PlayId = Play->GetID(), LeftId = Left->GetID(), RightId = Right->GetID();
            const FName PlayPin = Play->Interface.Outputs[0].Name, LeftPin = Left->Interface.Inputs[0].Name, RightPin = Right->Interface.Inputs[0].Name;
            const FGuid Wave = AddStemPlayer(W, Stem, Stem.SampleRate, FVector2D(300, 0), PlayId, PlayPin);
            bOk = Wave.IsValid() && W.Connect(Wave, TEXT("Out Left"), LeftId, LeftPin) && W.Connect(Wave, TEXT("Out Right"), RightId, RightPin);
        }
        else if (OutError.IsEmpty())
        {
            OutError = TEXT("The probe MetaSound lacks On Play or a stereo output.");
        }
        MCP_METASOUND_FINISH(Builder);
    }
    TArray<float> Left, Right;
    if (bOk)
    {
        Register(*Probe);
        bOk = Render(*Probe, Stem.SampleRate, Frames, TArray<McpMusicCheck::FRequest>(), Left, Right, OutError);
    }
    Probe->MarkAsGarbage();
    if (!bOk)
    {
        OutError = FString::Printf(TEXT("%s could not be decoded as played: %s"), *Stem.Path, *OutError);
        return false;
    }
    Left.SetNumZeroed(Frames);
    Right.SetNumZeroed(Frames);
    Stem.Left = MoveTemp(Left);
    Stem.Right = MoveTemp(Right);
    Stem.bAsPlayed = true;
    return true;
}
} // namespace McpMusicGraph
#endif
