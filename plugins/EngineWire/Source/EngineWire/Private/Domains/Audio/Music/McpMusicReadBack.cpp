// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Music/McpMusicGraph.h"

#if MCP_HAS_GRAPH_IR_METASOUND
#include "Domains/Audio/Music/McpMusicGraphParts.h"
#include "Core/Compatibility/McpMetaSoundCompat.h"
#include "Domains/Audio/McpMetaSoundReader.h"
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

bool ReadBack(UMetaSoundSource& Sound, McpMusicCheck::FWritten& Out, FString& OutError)
{
    Out = McpMusicCheck::FWritten();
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
    const FMetasoundFrontendNode* State = Builder.FindGraphInputNode(StateInput);
    const FMetasoundFrontendNode* Left = Builder.FindGraphOutputNode(LeftOut);
    const FMetasoundFrontendNode* Right = Builder.FindGraphOutputNode(RightOut);
    const FGuid PlayId = Play ? Play->GetID() : FGuid(), StateId = State ? State->GetID() : FGuid();
    const FGuid LeftId = Left ? Left->GetID() : FGuid(), RightId = Right ? Right->GetID() : FGuid();
    if (const FMetasoundFrontendClassInput* Input = Builder.FindGraphInput(StateInput))
    {
        Out.bHasState = Input->TypeName == FName(TEXT("Int32"));
        int32 Default = 0;
        const FMetasoundFrontendLiteral* Literal = McpMetaSoundCompat::GraphInputDefault(Builder, StateInput);
        Out.StateDefault = Literal && Literal->TryGet(Default) ? Default : 0;
    }
    // The proof reads each setting as the value set on its pin: a pin another node feeds holds none it can read, so it
    // is noted (the wiring rule fails on it, and play refuses a clock whose period is fed) and read as none.
    const auto Fed = [&R, &Out](const FGuid& Node, const TCHAR* Pin, const FString& Whose)
    {
        const bool bFed = R.Into(Node, Pin).Key.IsValid();
        if (bFed)
        {
            Out.Notes.Add(FString::Printf(TEXT("%s's %s is fed by another node, not a set value the proof can read"), *Whose, Pin));
        }
        return bFed;
    };
    const TArray<FGuid> Clocks = R.All(TEXT("UE"), TEXT("TriggerRepeat"), TEXT(""));
    Out.Clocks = Clocks.Num();
    const FGuid Clock = Clocks.Num() ? Clocks[0] : FGuid();
    if (Clock.IsValid())
    {
        Out.PeriodS = Fed(Clock, TEXT("Period"), TEXT("the clock")) ? 0.0 : R.Float(Clock, TEXT("Period"), 0.2);
        Out.bClockOnPlay = R.Into(Clock, TEXT("Start")).Key == PlayId && PlayId.IsValid();
    }
    for (const FGuid& Wave : R.All(TEXT("UE"), TEXT("Wave Player"), TEXT("Stereo")))
    {
        McpMusicCheck::FWrittenStem Stem;
        UObject* Asset = nullptr;
        const FMetasoundFrontendLiteral* WaveLiteral = Fed(Wave, TEXT("Wave Asset"), TEXT("a Wave Player")) ? nullptr : R.Literal(Wave, TEXT("Wave Asset"));
        if (WaveLiteral && WaveLiteral->TryGet(Asset) && Asset)
        {
            Stem.WavePath = Asset->GetPathName();
        }
        const FString Whose = Stem.WavePath.IsEmpty() ? FString(TEXT("a Wave Player")) : FPaths::GetBaseFilename(Stem.WavePath);
        for (const TCHAR* Pin : {TEXT("Start Time"), TEXT("Loop"), TEXT("Loop Start"), TEXT("Loop Duration"), TEXT("Maintain Audio Sync"), TEXT("Pitch Shift")})
        {
            Fed(Wave, Pin, Whose);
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
                    Out.Notes.Add(FString::Printf(TEXT("%s's channels are faded by different nodes"), *Whose));
                }
                Fade = Source.Key;
                const FGuid Target = Channel == 0 ? LeftId : RightId;
                (Channel == 0 ? Stem.bLeft : Stem.bRight) = Target.IsValid() && R.Reaches(Gain, TEXT("Out"), Target);
            }
        }
        if (Fade.IsValid())
        {
            Stem.FadeS = Fed(Fade, TEXT("Interp Time"), Whose + TEXT("'s crossfade")) ? -1.0 : R.Float(Fade, TEXT("Interp Time"), 0.1);
            const TPair<FGuid, FName> Get = R.Into(Fade, TEXT("Target"));
            if (R.Is(Get.Key, TEXT("Array"), TEXT("Get"), TEXT("Float:Array")))
            {
                TArray<float> Gains;
                const FMetasoundFrontendLiteral* Array = Fed(Get.Key, TEXT("Array"), Whose + TEXT("'s gain table")) ? nullptr : R.Literal(Get.Key, TEXT("Array"));
                if (Array && Array->TryGet(Gains))
                {
                    for (const float G : Gains)
                    {
                        Stem.Gains.Add(G);
                    }
                }
                Stem.bLatchOnClock = Clock.IsValid() && R.Into(Get.Key, TEXT("Trigger")).Key == Clock;
                const FGuid IndexFrom = R.Into(Get.Key, TEXT("Index")).Key;
                Stem.bIndexFromState = StateId.IsValid() && IndexFrom == StateId;
                if (IndexFrom.IsValid() && !Stem.bIndexFromState)
                {
                    Out.Notes.Add(FString::Printf(TEXT("%s's gain table Index is fed by another node than State"), *Whose));
                }
                int32 Index = 0;
                const FMetasoundFrontendLiteral* IndexLiteral = R.Literal(Get.Key, TEXT("Index"));
                Stem.IndexDefault = IndexLiteral && IndexLiteral->TryGet(Index) ? Index : 0;
            }
            else
            {
                Out.Notes.Add(FString::Printf(TEXT("%s's crossfade target is not a gain table read on the clock"), *Whose));
            }
        }
        else
        {
            Out.Notes.Add(FString::Printf(TEXT("%s plays without a crossfaded gain"), *Whose));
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
} // namespace McpMusicGraph
#endif
