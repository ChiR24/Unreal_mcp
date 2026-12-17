// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Soundscape/McpSweeteners.h"

#if MCP_HAS_SWEETENERS
#include "Core/Compatibility/McpMetaSoundCompat.h"
#include "Domains/Audio/McpMetaSoundReader.h"
#include "Domains/Audio/McpMetaSoundWriter.h"
#include "Domains/Audio/Music/McpMusicGraphParts.h"
#include "Interfaces/MetasoundFrontendSourceInterface.h"
#include "Interfaces/MetasoundOutputFormatInterfaces.h"
#include "Sound/SoundWave.h"

namespace McpSweeteners
{
using McpMusicGraph::LeftOut;
using McpMusicGraph::OnPlay;
using McpMusicGraph::RightOut;

void CheckGraph(const FWritten& W, const FSpec& Spec, McpMusicCheck::FChecked& C)
{
    TArray<FString> Asked;
    for (const McpMusicScore::FStem& Each : Spec.Sounds)
    {
        Asked.Add(Each.Wave ? Each.Wave->GetPathName() : Each.Path);
    }
    const float P = float(Spec.Probability());
    C.Add(TEXT("source"), W.bStereo && !W.bOneShot, FString::Printf(TEXT("a %s %s source"), W.bStereo ? TEXT("stereo") : TEXT("non-stereo"), W.bOneShot ? TEXT("one-shot") : TEXT("looping")));
    C.Add(TEXT("seed"), W.bHasSeed && W.bCoinSeeded && W.bPickSeeded && !W.bShared,
          FString::Printf(TEXT("the Int32 input Seed %s the coin and %s the picker, whose shared state is %s"), W.bCoinSeeded ? TEXT("seeds") : TEXT("does not seed"),
                          W.bPickSeeded ? TEXT("seeds") : TEXT("does not seed"), W.bShared ? TEXT("on (emitters would share one sequence)") : TEXT("off")));
    C.Add(TEXT("clock"), W.Clocks == 1 && W.bClockOnPlay && float(W.PeriodS) == float(Spec.PeriodS),
          FString::Printf(TEXT("%d Trigger Repeat%s, %s On Play, every %.6f s (asked %.6f)"), W.Clocks, W.Clocks == 1 ? TEXT("") : TEXT("s"), W.bClockOnPlay ? TEXT("started by") : TEXT("not started by"),
                          W.PeriodS, Spec.PeriodS));
    // A coin set outside (0, 0.5], or not set at all (fed by another node, read back as -1), is one no compile writes.
    const bool bCoinRange = W.Probability > 0.0 && float(W.Probability) <= 0.5f;
    C.Add(TEXT("coin"), W.bCoinOnClock && float(W.Probability) == P && bCoinRange,
          FString::Printf(TEXT("a Trigger Filter %s the clock lets a tick through with p %.6f (asked %.6f, %.2f a minute)%s"), W.bCoinOnClock ? TEXT("on") : TEXT("off"), W.Probability, double(P),
                          Spec.RatePerMinute, bCoinRange ? TEXT("") : W.Probability < 0.0 ? TEXT("; its probability is not set (fed by another node)") : TEXT("; outside the 0 to 0.5 a sweetener's coin takes")));
    const bool bWeights = Spec.Weights.Num() ? W.Weights == Spec.Weights : W.Weights.Num() == 0;
    C.Add(TEXT("picker"), W.bPickOnHeads && W.Waves == Asked && bWeights && W.NoRepeats == Spec.NoRepeats,
          FString::Printf(TEXT("a wave Random Get %s heads over %d one-shots (%d asked)%s, no-repeat order %d (asked %d)"), W.bPickOnHeads ? TEXT("on") : TEXT("off"), W.Waves.Num(), Asked.Num(),
                          bWeights ? TEXT(", the weights asked") : TEXT(", other weights"), W.NoRepeats, Spec.NoRepeats));
    C.Add(TEXT("player"), W.bPlayOnPick && W.bWaveFromPick && !W.bLoop && W.bLeft && W.bRight,
          FString::Printf(TEXT("a Wave Player %s each pick and plays %s, %s, into %s"), W.bPlayOnPick ? TEXT("started by") : TEXT("not started by"), W.bWaveFromPick ? TEXT("the wave picked") : TEXT("another wave"),
                          W.bLoop ? TEXT("looping") : TEXT("once"), W.bLeft && W.bRight ? TEXT("both outputs") : TEXT("not both outputs")));
    if (W.Notes.Num())
    {
        C.Add(TEXT("reading"), false, FString::Join(W.Notes, TEXT("; ")));
    }
}

bool Write(UMetaSoundSource& Sound, const FSpec& Spec, int32 Seed, FString& OutError)
{
    TScriptInterface<IMetaSoundDocumentInterface> Document(&Sound);
    MCP_METASOUND_BUILDER(Builder, Document);
    Sound.Modify();
    if (!McpMusicGraph::MakeLoopingStereo(Builder, Document, Sound, OutError))
    {
        MCP_METASOUND_FINISH(Builder);
        return false;
    }
    FMcpMetaSoundWriter W{Builder, OutError};
    W.RemoveAuthoredNodes(Document->GetConstDocument());
    if (!Builder.FindGraphInputNode(SeedInput))
    {
        FMetasoundFrontendClassInput Input;
        Input.Name = SeedInput;
        Input.TypeName = FName(TEXT("Int32"));
        Input.VertexID = FGuid::NewGuid();
        Input.NodeID = FGuid::NewGuid();
        Input.AccessType = EMetasoundFrontendVertexAccessType::Reference;
#if MCP_HAS_METASOUND_CLASS_INPUT_PAGE_DEFAULTS
        FMetasoundFrontendLiteral First;
        First.Set(Seed);
        Input.InitDefault(MoveTemp(First));
#endif
        if (!Builder.AddGraphInput(Input))
        {
            OutError = TEXT("Could not add the Seed input.");
            MCP_METASOUND_FINISH(Builder);
            return false;
        }
    }
    {
        FMetasoundFrontendLiteral Default;
        Default.Set(Seed);
        Builder.SetGraphInputDefault(SeedInput, Default);
    }
    const FMetasoundFrontendNode* Play = Builder.FindGraphInputNode(OnPlay);
    const FMetasoundFrontendNode* SeedNode = Builder.FindGraphInputNode(SeedInput);
    const FMetasoundFrontendNode* Left = Builder.FindGraphOutputNode(LeftOut);
    const FMetasoundFrontendNode* Right = Builder.FindGraphOutputNode(RightOut);
    if (!Play || !SeedNode || !Left || !Right)
    {
        OutError = TEXT("The MetaSound lacks On Play, the Seed input or a stereo output.");
        MCP_METASOUND_FINISH(Builder);
        return false;
    }
    const FGuid PlayId = Play->GetID(), SeedId = SeedNode->GetID(), LeftId = Left->GetID(), RightId = Right->GetID();
    const FName PlayPin = Play->Interface.Outputs[0].Name, SeedPin = SeedNode->Interface.Outputs[0].Name;
    const FName LeftPin = Left->Interface.Inputs[0].Name, RightPin = Right->Interface.Inputs[0].Name;
    TArray<UObject*> Waves;
    for (const McpMusicScore::FStem& Each : Spec.Sounds)
    {
        Waves.Add(Each.Wave);
    }
    const FGuid Clock = W.Add(TEXT("UE"), TEXT("TriggerRepeat"), TEXT(""), FVector2D(200, 0));
    bool bOk = Clock.IsValid() && W.Default(Clock, TEXT("Period"), float(Spec.PeriodS)) && W.Connect(PlayId, PlayPin, Clock, TEXT("Start"));
    const FGuid Coin = bOk ? W.Add(TEXT("UE"), TEXT("Trigger Filter"), TEXT(""), FVector2D(450, 0)) : FGuid();
    bOk = bOk && Coin.IsValid() && W.Default(Coin, TEXT("Probability"), float(Spec.Probability())) && W.Connect(Clock, TEXT("RepeatOut"), Coin, TEXT("Trigger")) &&
          W.Connect(SeedId, SeedPin, Coin, TEXT("Seed"));
    const FGuid Pick = bOk ? W.Add(TEXT("Array"), TEXT("Random Get"), TEXT("WaveAsset:Array"), FVector2D(700, 0)) : FGuid();
    bOk = bOk && Pick.IsValid() && W.Default(Pick, TEXT("In Array"), Waves) && W.Default(Pick, TEXT("No Repeats"), Spec.NoRepeats) && W.Default(Pick, TEXT("Enable Shared State"), false) &&
          (Spec.Weights.Num() == 0 || W.Default(Pick, TEXT("Weights"), Spec.Weights)) && W.Connect(Coin, TEXT("Heads"), Pick, TEXT("Next")) && W.Connect(SeedId, SeedPin, Pick, TEXT("Seed"));
    const FGuid Wave = bOk ? W.Add(TEXT("UE"), TEXT("Wave Player"), TEXT("Stereo"), FVector2D(1000, 0)) : FGuid();
    bOk = bOk && Wave.IsValid() && W.Default(Wave, TEXT("Loop"), false) && W.Connect(Pick, TEXT("On Next"), Wave, TEXT("Play")) && W.Connect(Pick, TEXT("Value"), Wave, TEXT("Wave Asset")) &&
          W.Connect(Wave, TEXT("Out Left"), LeftId, LeftPin) && W.Connect(Wave, TEXT("Out Right"), RightId, RightPin);
    MCP_METASOUND_FINISH(Builder);
    if (!bOk)
    {
        return false; // the caller takes the step back: a part-built graph is neither marked to save nor registered
    }
    Sound.MarkPackageDirty();
    McpMusicGraph::Register(Sound);
    return true;
}

bool CanWrite(UMetaSoundSource& Sound, FString& OutError)
{
    TScriptInterface<IMetaSoundDocumentInterface> Document(&Sound);
    MCP_METASOUND_BUILDER(Builder, Document);
    const FMetasoundFrontendClassInput* Input = Builder.FindGraphInput(SeedInput);
    const FName Type = Input ? Input->TypeName : FName();
    MCP_METASOUND_FINISH(Builder);
    if (Input && Type != FName(TEXT("Int32")))
    {
        OutError = FString::Printf(TEXT("%s has a %s input named Seed, where the sweeteners set an Int32 one: give another assetPath, or rename that input."), *Sound.GetPathName(),
                                   *Type.ToString());
        return false;
    }
    return true;
}

bool ReadBack(UMetaSoundSource& Sound, FWritten& Out, FString& OutError)
{
    Out = FWritten();
    TScriptInterface<IMetaSoundDocumentInterface> Document(&Sound);
    MCP_METASOUND_BUILDER(Builder, Document);
    const FMetasoundFrontendDocument& Doc = Document->GetConstDocument();
    const FMcpMetaSoundReader R(Doc);
    {
        const Metasound::Engine::FOutputAudioFormatInfoMap& Formats = Metasound::Engine::GetOutputAudioFormatInfo();
        const Metasound::Engine::FOutputAudioFormatInfo* Stereo = Formats.Find(EMetaSoundOutputAudioFormat::Stereo);
        Out.bStereo = Stereo && Doc.Interfaces.Contains(Stereo->InterfaceVersion);
        Out.bOneShot = Doc.Interfaces.Contains(Metasound::Frontend::SourceOneShotInterface::GetVersion());
    }
    const FMetasoundFrontendNode* Play = Builder.FindGraphInputNode(OnPlay);
    const FMetasoundFrontendNode* SeedNode = Builder.FindGraphInputNode(SeedInput);
    const FMetasoundFrontendNode* Left = Builder.FindGraphOutputNode(LeftOut);
    const FMetasoundFrontendNode* Right = Builder.FindGraphOutputNode(RightOut);
    const FGuid PlayId = Play ? Play->GetID() : FGuid(), SeedId = SeedNode ? SeedNode->GetID() : FGuid();
    if (const FMetasoundFrontendClassInput* Input = Builder.FindGraphInput(SeedInput))
    {
        Out.bHasSeed = Input->TypeName == FName(TEXT("Int32"));
        int32 Default = -1;
        const FMetasoundFrontendLiteral* Literal = McpMetaSoundCompat::GraphInputDefault(Builder, SeedInput);
        Out.SeedDefault = Literal && Literal->TryGet(Default) ? Default : -1;
    }
    // The replay reads each setting as the value set on its pin: a pin another node feeds has no value it can read, so
    // it is noted and read as none (no tick, no probability, no one-shots), which the rules and the handlers refuse.
    const auto Fed = [&R, &Out](const FGuid& Node, const TCHAR* Pin, const TCHAR* What)
    {
        const bool bFed = R.Into(Node, Pin).Key.IsValid();
        if (bFed)
        {
            Out.Notes.Add(FString::Printf(TEXT("the %s's %s is fed by another node, not a set value the replay can read"), What, Pin));
        }
        return bFed;
    };
    const TArray<FGuid> Clocks = R.All(TEXT("UE"), TEXT("TriggerRepeat"), TEXT(""));
    Out.Clocks = Clocks.Num();
    const FGuid Clock = Clocks.Num() ? Clocks[0] : FGuid();
    if (Clock.IsValid())
    {
        Out.PeriodS = Fed(Clock, TEXT("Period"), TEXT("Trigger Repeat")) ? 0.0 : R.Float(Clock, TEXT("Period"), 0.2);
        Out.bClockOnPlay = PlayId.IsValid() && R.Into(Clock, TEXT("Start")).Key == PlayId;
    }
    const TArray<FGuid> Coins = R.All(TEXT("UE"), TEXT("Trigger Filter"), TEXT(""));
    const FGuid Coin = Coins.Num() == 1 ? Coins[0] : FGuid();
    if (Coin.IsValid())
    {
        Out.Probability = Fed(Coin, TEXT("Probability"), TEXT("Trigger Filter")) ? -1.0 : R.Float(Coin, TEXT("Probability"), 1.0);
        Out.bCoinOnClock = Clock.IsValid() && R.Into(Coin, TEXT("Trigger")).Key == Clock;
        Out.bCoinSeeded = SeedId.IsValid() && R.Into(Coin, TEXT("Seed")).Key == SeedId;
    }
    else
    {
        Out.Notes.Add(FString::Printf(TEXT("%d Trigger Filters where the clock should have one"), Coins.Num()));
    }
    const TArray<FGuid> Picks = R.All(TEXT("Array"), TEXT("Random Get"), TEXT("WaveAsset:Array"));
    const FGuid Pick = Picks.Num() == 1 ? Picks[0] : FGuid();
    if (Pick.IsValid())
    {
        TArray<UObject*> Assets;
        const FMetasoundFrontendLiteral* Array = Fed(Pick, TEXT("In Array"), TEXT("Random Get")) ? nullptr : R.Literal(Pick, TEXT("In Array"));
        if (Array && Array->TryGet(Assets))
        {
            for (const UObject* Asset : Assets)
            {
                Out.Waves.Add(Asset ? Asset->GetPathName() : FString());
            }
        }
        const FMetasoundFrontendLiteral* Weights = Fed(Pick, TEXT("Weights"), TEXT("Random Get")) ? nullptr : R.Literal(Pick, TEXT("Weights"));
        if (Weights)
        {
            Weights->TryGet(Out.Weights);
        }
        int32 Order = 1; // the node's default
        const FMetasoundFrontendLiteral* NoRepeats = Fed(Pick, TEXT("No Repeats"), TEXT("Random Get")) ? nullptr : R.Literal(Pick, TEXT("No Repeats"));
        Out.NoRepeats = NoRepeats && NoRepeats->TryGet(Order) ? Order : 1;
        bool bShared = false;
        const FMetasoundFrontendLiteral* Shared = R.Literal(Pick, TEXT("Enable Shared State"));
        Out.bShared = Fed(Pick, TEXT("Enable Shared State"), TEXT("Random Get")) || (Shared && Shared->TryGet(bShared) && bShared);
        Out.bPickOnHeads = Coin.IsValid() && R.Into(Pick, TEXT("Next")) == TPair<FGuid, FName>(Coin, FName(TEXT("Heads")));
        Out.bPickSeeded = SeedId.IsValid() && R.Into(Pick, TEXT("Seed")).Key == SeedId;
    }
    else
    {
        Out.Notes.Add(FString::Printf(TEXT("%d wave Random Gets where the filter should feed one"), Picks.Num()));
    }
    const TArray<FGuid> Players = R.All(TEXT("UE"), TEXT("Wave Player"), TEXT("Stereo"));
    if (Players.Num() == 1)
    {
        const FGuid Wave = Players[0];
        Out.bPlayOnPick = Pick.IsValid() && R.Into(Wave, TEXT("Play")) == TPair<FGuid, FName>(Pick, FName(TEXT("On Next")));
        Out.bWaveFromPick = Pick.IsValid() && R.Into(Wave, TEXT("Wave Asset")) == TPair<FGuid, FName>(Pick, FName(TEXT("Value")));
        bool bLoop = false;
        const FMetasoundFrontendLiteral* Loop = R.Literal(Wave, TEXT("Loop"));
        Out.bLoop = Fed(Wave, TEXT("Loop"), TEXT("Wave Player")) || (Loop && Loop->TryGet(bLoop) && bLoop);
        Out.bLeft = Left && R.Reaches(Wave, TEXT("Out Left"), Left->GetID());
        Out.bRight = Right && R.Reaches(Wave, TEXT("Out Right"), Right->GetID());
    }
    else
    {
        Out.Notes.Add(FString::Printf(TEXT("%d stereo Wave Players where the picker should feed one"), Players.Num()));
    }
    MCP_METASOUND_FINISH(Builder);
    if (!Pick.IsValid() && !Coin.IsValid())
    {
        OutError = TEXT("The MetaSound has no Trigger Filter and no wave Random Get: it is not a sweetener source.");
        return false;
    }
    return true;
}
} // namespace McpSweeteners
#endif
