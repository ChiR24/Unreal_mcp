// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Music/McpMusicGraph.h"

#if MCP_HAS_GRAPH_IR_METASOUND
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
namespace
{
const FName OnPlay(TEXT("UE.Source.OnPlay"));
const FName LeftOut(TEXT("UE.OutputFormat.Stereo.Audio:0"));
const FName RightOut(TEXT("UE.OutputFormat.Stereo.Audio:1"));
const FName StateInput(TEXT("State"));

// The document read as nodes by class, literals by input name, and edges by the input they feed.
struct FReader
{
    const FMetasoundFrontendDocument& Doc;
    const FMetasoundFrontendGraph& Graph;
    TMap<FGuid, const FMetasoundFrontendNode*> Nodes;
    TMap<FGuid, FMetasoundFrontendClassName> Classes;

    explicit FReader(const FMetasoundFrontendDocument& InDoc) : Doc(InDoc), Graph(InDoc.RootGraph.GetConstDefaultGraph())
    {
        for (const FMetasoundFrontendNode& Node : Graph.Nodes)
        {
            Nodes.Add(Node.GetID(), &Node);
            if (const FMetasoundFrontendClass* Class = Doc.Dependencies.FindByPredicate([&](const FMetasoundFrontendClass& Each) { return Each.ID == Node.ClassID; }))
            {
                Classes.Add(Node.GetID(), Class->Metadata.GetClassName());
            }
        }
    }

    bool Is(const FGuid& Node, const TCHAR* Namespace, const TCHAR* Name, const TCHAR* Variant) const
    {
        const FMetasoundFrontendClassName* Class = Classes.Find(Node);
        return Class && Class->Namespace == FName(Namespace) && Class->Name == FName(Name) && Class->Variant == FName(Variant);
    }

    TArray<FGuid> All(const TCHAR* Namespace, const TCHAR* Name, const TCHAR* Variant) const
    {
        TArray<FGuid> Out;
        for (const FMetasoundFrontendNode& Node : Graph.Nodes)
        {
            if (Is(Node.GetID(), Namespace, Name, Variant))
            {
                Out.Add(Node.GetID());
            }
        }
        return Out;
    }

    const FMetasoundFrontendLiteral* Literal(const FGuid& Node, const TCHAR* Input) const
    {
        const FMetasoundFrontendNode* const* Found = Nodes.Find(Node);
        if (!Found)
        {
            return nullptr;
        }
        const FMetasoundFrontendVertex* Vertex = (*Found)->Interface.Inputs.FindByPredicate([&](const FMetasoundFrontendVertex& Each) { return Each.Name == FName(Input); });
        if (!Vertex)
        {
            return nullptr;
        }
        const FMetasoundFrontendVertexLiteral* Value = (*Found)->InputLiterals.FindByPredicate([&](const FMetasoundFrontendVertexLiteral& Each) { return Each.VertexID == Vertex->VertexID; });
        return Value ? &Value->Value : nullptr;
    }

    double Float(const FGuid& Node, const TCHAR* Input, double Fallback) const
    {
        float Value = 0.f;
        const FMetasoundFrontendLiteral* L = Literal(Node, Input);
        return L && L->TryGet(Value) ? double(Value) : Fallback;
    }

    // The node and output that feed an input (none: an invalid guid).
    TPair<FGuid, FName> Into(const FGuid& Node, const TCHAR* Input) const
    {
        const FMetasoundFrontendNode* const* Found = Nodes.Find(Node);
        const FMetasoundFrontendVertex* Vertex = Found ? (*Found)->Interface.Inputs.FindByPredicate([&](const FMetasoundFrontendVertex& Each) { return Each.Name == FName(Input); }) : nullptr;
        if (!Vertex)
        {
            return TPair<FGuid, FName>(FGuid(), NAME_None);
        }
        for (const FMetasoundFrontendEdge& Edge : Graph.Edges)
        {
            if (Edge.ToNodeID == Node && Edge.ToVertexID == Vertex->VertexID)
            {
                const FMetasoundFrontendNode* const* From = Nodes.Find(Edge.FromNodeID);
                const FMetasoundFrontendVertex* Out = From ? (*From)->Interface.Outputs.FindByPredicate([&](const FMetasoundFrontendVertex& Each) { return Each.VertexID == Edge.FromVertexID; }) : nullptr;
                return TPair<FGuid, FName>(Edge.FromNodeID, Out ? Out->Name : NAME_None);
            }
        }
        return TPair<FGuid, FName>(FGuid(), NAME_None);
    }

    // Nodes an output feeds, through any input.
    TArray<FGuid> From(const FGuid& Node, FName Output) const
    {
        TArray<FGuid> Out;
        const FMetasoundFrontendNode* const* Found = Nodes.Find(Node);
        const FMetasoundFrontendVertex* Vertex = Found ? (*Found)->Interface.Outputs.FindByPredicate([&](const FMetasoundFrontendVertex& Each) { return Each.Name == Output; }) : nullptr;
        for (const FMetasoundFrontendEdge& Edge : Graph.Edges)
        {
            if (Vertex && Edge.FromNodeID == Node && Edge.FromVertexID == Vertex->VertexID)
            {
                Out.AddUnique(Edge.ToNodeID);
            }
        }
        return Out;
    }

    // Whether an audio output reaches Target through Add nodes only.
    bool Reaches(const FGuid& Start, FName Output, const FGuid& Target) const
    {
        TArray<FGuid> Queue = From(Start, Output);
        TSet<FGuid> Seen;
        for (int32 Head = 0; Head < Queue.Num(); ++Head)
        {
            const FGuid Node = Queue[Head];
            if (Node == Target)
            {
                return true;
            }
            if (Seen.Contains(Node) || !Is(Node, TEXT("UE"), TEXT("Add"), TEXT("Audio")))
            {
                continue;
            }
            Seen.Add(Node);
            Queue.Append(From(Node, TEXT("Out")));
        }
        return false;
    }
};
// The source made a looping stereo one: the output format becomes stereo and the one-shot interface (On Finished)
// goes.
bool MakeLoopingStereo(FMetaSoundFrontendDocumentBuilder& Builder, TScriptInterface<IMetaSoundDocumentInterface>& Document, UMetaSoundSource& Sound, FString& OutError)
{
    const Metasound::Engine::FOutputAudioFormatInfoMap& Formats = Metasound::Engine::GetOutputAudioFormatInfo();
    const Metasound::Engine::FOutputAudioFormatInfo* Stereo = Formats.Find(EMetaSoundOutputAudioFormat::Stereo);
    const FMetasoundFrontendDocument& Doc = Document->GetConstDocument();
    TArray<FMetasoundFrontendVersion> Remove, Add;
    for (const auto& Pair : Formats)
    {
        if (Pair.Key != EMetaSoundOutputAudioFormat::Stereo && Doc.Interfaces.Contains(Pair.Value.InterfaceVersion))
        {
            Remove.Add(Pair.Value.InterfaceVersion);
        }
    }
    if (Doc.Interfaces.Contains(Metasound::Frontend::SourceOneShotInterface::GetVersion()))
    {
        Remove.Add(Metasound::Frontend::SourceOneShotInterface::GetVersion());
    }
    if (Stereo && !Doc.Interfaces.Contains(Stereo->InterfaceVersion))
    {
        Add.Add(Stereo->InterfaceVersion);
    }
    if (Remove.Num() || Add.Num())
    {
        Metasound::Frontend::FModifyInterfaceOptions Options(Remove, Add);
        if (!Builder.ModifyInterfaces(MoveTemp(Options)))
        {
            OutError = TEXT("The MetaSound's interfaces could not be made a looping stereo source.");
            return false;
        }
    }
    Sound.OutputFormat = EMetaSoundOutputAudioFormat::Stereo;
    return true;
}

// A stem's looping stereo Wave Player, started by On Play on its first downbeat and looping its whole bars. Times
// sit half a frame in, so the reader's truncation lands on the frame meant.
FGuid AddStemPlayer(FMcpMetaSoundWriter& W, const McpMusicScore::FStem& Stem, double SR, const FVector2D& At, const FGuid& PlayId, FName PlayPin)
{
    const float StartS = float((Stem.StartFrame + 0.5) / SR);
    const FGuid Wave = W.Add(TEXT("UE"), TEXT("Wave Player"), TEXT("Stereo"), At);
    const bool bOk = Wave.IsValid() && W.Default(Wave, TEXT("Wave Asset"), static_cast<UObject*>(Stem.Wave)) && W.Default(Wave, TEXT("Start Time"), StartS) &&
                     W.Default(Wave, TEXT("Loop"), true) && W.Default(Wave, TEXT("Loop Start"), StartS) && W.Default(Wave, TEXT("Loop Duration"), float(Stem.LoopFrames / SR)) &&
                     W.Default(Wave, TEXT("Maintain Audio Sync"), true) && W.Connect(PlayId, PlayPin, Wave, TEXT("Play"));
    return bOk ? Wave : FGuid();
}

void Register(UMetaSoundSource& Sound)
{
    Sound.ConformObjectToDocument();
#if __has_include("MetasoundEditorSubsystem.h")
    if (UMetaSoundEditorSubsystem* Editor = GEditor ? GEditor->GetEditorSubsystem<UMetaSoundEditorSubsystem>() : nullptr)
    {
        Editor->RegisterGraphWithFrontend(Sound);
    }
#endif
}
} // namespace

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
    Sound.MarkPackageDirty();
    Register(Sound);
    return bOk;
}

bool ReadBack(UMetaSoundSource& Sound, McpMusicCheck::FWritten& Out, FString& OutError)
{
    Out = McpMusicCheck::FWritten();
    TScriptInterface<IMetaSoundDocumentInterface> Document(&Sound);
    MCP_METASOUND_BUILDER(Builder, Document);
    const FMetasoundFrontendDocument& Doc = Document->GetConstDocument();
    const FReader R(Doc);
    {
        const Metasound::Engine::FOutputAudioFormatInfoMap& Formats = Metasound::Engine::GetOutputAudioFormatInfo();
        const Metasound::Engine::FOutputAudioFormatInfo* Stereo = Formats.Find(EMetaSoundOutputAudioFormat::Stereo);
        Out.bStereo = Stereo && Doc.Interfaces.Contains(Stereo->InterfaceVersion);
        Out.bOneShot = Doc.Interfaces.Contains(Metasound::Frontend::SourceOneShotInterface::GetVersion());
    }
    const FMetasoundFrontendNode* Play = Builder.FindGraphInputNode(OnPlay);
    const FMetasoundFrontendNode* State = Builder.FindGraphInputNode(StateInput);
    const FMetasoundFrontendNode* Left = Builder.FindGraphOutputNode(LeftOut);
    const FMetasoundFrontendNode* Right = Builder.FindGraphOutputNode(RightOut);
    const FGuid PlayId = Play ? Play->GetID() : FGuid(), StateId = State ? State->GetID() : FGuid();
    const FGuid LeftId = Left ? Left->GetID() : FGuid(), RightId = Right ? Right->GetID() : FGuid();
    if (const FMetasoundFrontendClassInput* Input = Builder.FindGraphInput(StateInput))
    {
        Out.bHasState = Input->TypeName == FName(TEXT("Int32"));
        int32 Default = 0;
        const FMetasoundFrontendLiteral* Literal = Builder.GetGraphInputDefault(StateInput);
        Out.StateDefault = Literal && Literal->TryGet(Default) ? Default : 0;
    }
    const TArray<FGuid> Clocks = R.All(TEXT("UE"), TEXT("TriggerRepeat"), TEXT(""));
    Out.Clocks = Clocks.Num();
    const FGuid Clock = Clocks.Num() ? Clocks[0] : FGuid();
    if (Clock.IsValid())
    {
        Out.PeriodS = R.Float(Clock, TEXT("Period"), 0.2);
        Out.bClockOnPlay = R.Into(Clock, TEXT("Start")).Key == PlayId && PlayId.IsValid();
    }
    for (const FGuid& Wave : R.All(TEXT("UE"), TEXT("Wave Player"), TEXT("Stereo")))
    {
        McpMusicCheck::FWrittenStem Stem;
        UObject* Asset = nullptr;
        const FMetasoundFrontendLiteral* WaveLiteral = R.Literal(Wave, TEXT("Wave Asset"));
        if (WaveLiteral && WaveLiteral->TryGet(Asset) && Asset)
        {
            Stem.WavePath = Asset->GetPathName();
        }
        bool bFlag = false;
        const FMetasoundFrontendLiteral* Loop = R.Literal(Wave, TEXT("Loop"));
        Stem.bLoop = Loop && Loop->TryGet(bFlag) && bFlag;
        bFlag = false;
        const FMetasoundFrontendLiteral* Sync = R.Literal(Wave, TEXT("Maintain Audio Sync"));
        Stem.bMaintainSync = Sync && Sync->TryGet(bFlag) && bFlag;
        Stem.StartTimeS = R.Float(Wave, TEXT("Start Time"), 0.0);
        Stem.LoopStartS = R.Float(Wave, TEXT("Loop Start"), 0.0);
        Stem.LoopDurationS = R.Float(Wave, TEXT("Loop Duration"), -1.0);
        Stem.PitchShift = R.Float(Wave, TEXT("Pitch Shift"), 0.0);
        Stem.bPlayOnPlay = PlayId.IsValid() && R.Into(Wave, TEXT("Play")).Key == PlayId;
        // Left channel: the Multiply it feeds, the InterpTo on that Multiply's gain, the Array Get on its target.
        FGuid Fade;
        for (int32 Channel = 0; Channel < 2; ++Channel)
        {
            for (const FGuid& Gain : R.From(Wave, Channel == 0 ? TEXT("Out Left") : TEXT("Out Right")))
            {
                if (!R.Is(Gain, TEXT("UE"), TEXT("Multiply"), TEXT("Audio by Float")))
                {
                    continue;
                }
                const TPair<FGuid, FName> Source = R.Into(Gain, TEXT("AdditionalOperands"));
                if (!R.Is(Source.Key, TEXT("UE"), TEXT("InterpTo"), TEXT("Audio")))
                {
                    continue;
                }
                if (Fade.IsValid() && Fade != Source.Key)
                {
                    Out.Notes.Add(FString::Printf(TEXT("%s's channels are faded by different nodes"), *FPaths::GetBaseFilename(Stem.WavePath)));
                }
                Fade = Source.Key;
                const FGuid Target = Channel == 0 ? LeftId : RightId;
                (Channel == 0 ? Stem.bLeft : Stem.bRight) = Target.IsValid() && R.Reaches(Gain, TEXT("Out"), Target);
            }
        }
        if (Fade.IsValid())
        {
            Stem.FadeS = R.Float(Fade, TEXT("Interp Time"), 0.1);
            const TPair<FGuid, FName> Get = R.Into(Fade, TEXT("Target"));
            if (R.Is(Get.Key, TEXT("Array"), TEXT("Get"), TEXT("Float:Array")))
            {
                TArray<float> Gains;
                const FMetasoundFrontendLiteral* Array = R.Literal(Get.Key, TEXT("Array"));
                if (Array && Array->TryGet(Gains))
                {
                    for (const float G : Gains)
                    {
                        Stem.Gains.Add(G);
                    }
                }
                Stem.bLatchOnClock = Clock.IsValid() && R.Into(Get.Key, TEXT("Trigger")).Key == Clock;
                Stem.bIndexFromState = StateId.IsValid() && R.Into(Get.Key, TEXT("Index")).Key == StateId;
                int32 Index = 0;
                const FMetasoundFrontendLiteral* IndexLiteral = R.Literal(Get.Key, TEXT("Index"));
                Stem.IndexDefault = IndexLiteral && IndexLiteral->TryGet(Index) ? Index : 0;
            }
            else
            {
                Out.Notes.Add(FString::Printf(TEXT("%s's crossfade target is not a gain table read on the clock"), *FPaths::GetBaseFilename(Stem.WavePath)));
            }
        }
        else
        {
            Out.Notes.Add(FString::Printf(TEXT("%s plays without a crossfaded gain"), *FPaths::GetBaseFilename(Stem.WavePath)));
        }
        Out.Stems.Add(MoveTemp(Stem));
    }
    MCP_METASOUND_FINISH(Builder);
    if (Out.Stems.Num() == 0)
    {
        OutError = TEXT("The MetaSound plays no stereo Wave Player: it is not an adaptive score.");
        return false;
    }
    return true;
}

bool Render(UMetaSoundSource& Sound, double SampleRate, int32 Frames, const TArray<McpMusicCheck::FRequest>& Requests, TArray<float>& OutLeft, TArray<float>& OutRight, FString& OutError)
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
    ISoundGeneratorPtr Generator = Sound.CreateSoundGenerator(Params, TArray<FAudioParameter>());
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
