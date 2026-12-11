// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Music/McpMusicGraph.h"

#if MCP_HAS_GRAPH_IR_METASOUND
#include "Domains/Audio/Music/McpMusicGraphParts.h"
#include "Domains/Audio/McpMetaSoundWriter.h"
#include "Editor.h"
#include "Interfaces/MetasoundFrontendSourceInterface.h"
#include "Interfaces/MetasoundOutputFormatInterfaces.h"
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

McpMetaSoundRender::FJob Job(UMetaSoundSource& Sound, double SampleRate, int32 Frames, const TArray<McpMusicCheck::FRequest>& Requests, const TArray<FAudioParameter>& Parameters)
{
    McpMetaSoundRender::FJob Out;
    Out.Sound.Reset(&Sound);
    Out.SampleRate = SampleRate;
    Out.Channels = 2;
    Out.CallbackFrames = BlockFrames(Sound, SampleRate);
    Out.Frames = Frames;
    Out.Parameters = Parameters;
    Out.IntInput = StateInput;
    for (const McpMusicCheck::FRequest& Request : Requests)
    {
        Out.IntChanges.Emplace(Request.Frame, Request.State);
    }
    return Out;
}

bool StemProbe(const McpMusicScore::FStem& Stem, int32 Frames, McpMetaSoundRender::FJob& OutJob, FString& OutError)
{
    if (!Stem.Wave)
    {
        OutError = FString::Printf(TEXT("%s has no wave to decode."), *Stem.Path);
        return false;
    }
    // A transient probe: the stem alone through a Wave Player set as the plan sets it (start, loop), straight to the
    // outputs, rendered by the same generator as the score; what comes out is what the score's Wave Player plays,
    // codec and loop seams included.
    UMetaSoundSource* Probe = McpMetaSoundRender::MakeProbe(TEXT("MusicStemProbe"), nullptr);
    TScriptInterface<IMetaSoundDocumentInterface> Document(Probe);
    bool bOk = false;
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
    if (!bOk)
    {
        Probe->MarkAsGarbage();
        OutError = FString::Printf(TEXT("%s could not be decoded as played: %s"), *Stem.Path, *OutError);
        return false;
    }
    Register(*Probe);
    OutJob = Job(*Probe, Stem.SampleRate, Frames, TArray<McpMusicCheck::FRequest>());
    OutJob.Label = FString::Printf(TEXT("%s could not be decoded as played"), *Stem.Path);
    OutJob.bDiscard = true;
    OutJob.Waves.Add(Stem.Wave);
    return true;
}

void TakeAsPlayed(McpMusicScore::FStem& Stem, McpMetaSoundRender::FRendered&& Rendered, int32 Frames)
{
    // Each render holds at least Frames (EndProve refuses one cut short): only its tail past them is let go.
    Stem.Left = MoveTemp(Rendered.Left);
    Stem.Right = MoveTemp(Rendered.Right);
    Stem.Left.SetNum(FMath::Min(Stem.Left.Num(), Frames));
    Stem.Right.SetNum(FMath::Min(Stem.Right.Num(), Frames));
    Stem.bAsPlayed = true;
}
} // namespace McpMusicGraph
#endif
