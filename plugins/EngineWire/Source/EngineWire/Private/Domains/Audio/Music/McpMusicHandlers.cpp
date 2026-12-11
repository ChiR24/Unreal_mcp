// Copyright (c) 2025 EngineWire Contributors

// analyze_music, compile_adaptive_music, audit_adaptive_music, play_adaptive_music and set_music_state: an adaptive
// score from stems and states (McpMusicScore, on Ellis's beat tracker), written as a looping stereo MetaSound whose
// state changes wait for the bar (McpMusicGraph), proven by a model check of the graph read back and by a render with
// scripted state changes (McpMusicCheck), and played on a Quartz clock at the score's tempo, started on its bar.

#include "Domains/Audio/McpAudioPrivate.h"
#include "Domains/Audio/Acoustics/McpAcousticPlace.h"
#include "Domains/Audio/Music/McpBeatTrack.h"
#include "Domains/Audio/Music/McpMusicCheck.h"
#include "Domains/Audio/Music/McpMusicGraph.h"
#include "Domains/Audio/Music/McpMusicScore.h"
#include "Domains/Audio/Music/McpMusicSteps.h"

#include "Components/AudioComponent.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include "Quartz/AudioMixerClockHandle.h"
#include "Quartz/QuartzSubsystem.h"
#include "Sound/SoundWave.h"

namespace McpAudioHandlers
{
bool HandleMusicActions(UEngineWireSubsystem* Self, const FString& RequestId, const FString& Lower, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    using namespace McpMusicSteps;
    const bool bAnalyze = Lower == TEXT("analyze_music"), bCompile = Lower == TEXT("compile_adaptive_music"), bAudit = Lower == TEXT("audit_adaptive_music");
    const bool bPlay = Lower == TEXT("play_adaptive_music"), bState = Lower == TEXT("set_music_state");
    if (!bAnalyze && !bCompile && !bAudit && !bPlay && !bState)
    {
        return false;
    }
    // play_adaptive_music places its actor in the open level, which must be the caller's to change.
    UWorld* World = bPlay ? McpAudioOwnLevelOrReply(Self, Socket, RequestId) : McpAudioEditorWorldOrReply(Self, Socket, RequestId);
    if (!World)
    {
        return true;
    }
    FString Error, Code;
    if (bPlay || bState)
    {
#if MCP_HAS_MUSIC_GRAPH
        FString ActorName = TEXT("MCP_AdaptiveMusic");
        Payload->TryGetStringField(TEXT("actorName"), ActorName);
        double Number = 0.0;
        if (bState)
        {
            UAudioComponent* Music = FindMusic(World, ActorName);
            if (!Music || !Payload->TryGetNumberField(TEXT("state"), Number))
            {
                Self->SendAutomationError(Socket, RequestId, Music ? TEXT("state (the state's index) is required.") : *FString::Printf(TEXT("No adaptive music actor '%s' (play_adaptive_music starts one)."), *ActorName),
                                          Music ? TEXT("INVALID_ARGUMENT") : TEXT("ACTOR_NOT_FOUND"));
                return true;
            }
            Music->SetIntParameter(StateParameter, int32(Number));
            TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
            Resp->SetNumberField(TEXT("state"), int32(Number));
            Resp->SetBoolField(TEXT("playing"), Music->IsPlaying());
            FString ClockName = TEXT("MCP_Music");
            Payload->TryGetStringField(TEXT("clockName"), ClockName);
            UQuartzSubsystem* Quartz = UQuartzSubsystem::Get(World);
            if (UQuartzClockHandle* Clock = Quartz ? Quartz->GetHandleForClock(World, FName(*ClockName)) : nullptr)
            {
                const FQuartzTransportTimeStamp Now = Clock->GetCurrentTimestamp(World);
                Resp->SetNumberField(TEXT("clockBar"), Now.Bars);
                Resp->SetNumberField(TEXT("clockBeat"), Now.Beat);
                Resp->SetNumberField(TEXT("clockRunSeconds"), Round(Clock->GetEstimatedRunTime(World), 1e-4));
                // Read from the clock as the audio renderer last reported it (its commands apply there).
                Resp->SetBoolField(TEXT("clockRunning"), Clock->IsClockRunning(World));
                Resp->SetNumberField(TEXT("clockBpm"), Round(Clock->GetBeatsPerMinute(World), 1e-4));
                Resp->SetNumberField(TEXT("clockBarSeconds"), Round(Clock->GetDurationOfQuantizationTypeInSeconds(World, EQuartzCommandQuantization::Bar), 1e-6));
            }
            McpHandlerUtils::MarkNoAssetsChanged(Resp);
            const FString Message = FString::Printf(TEXT("State %d requested of %s; the score changes on its next quantum."), int32(Number), *ActorName);
            Resp->SetStringField(TEXT("message"), Message);
            Self->SendAutomationResponse(Socket, RequestId, true, Message, Resp);
            return true;
        }
        FString AssetPath;
        Payload->TryGetStringField(TEXT("assetPath"), AssetPath);
        const FString Name = FPackageName::GetShortName(AssetPath);
        UMetaSoundSource* Sound = AssetPath.IsEmpty() ? nullptr : LoadObject<UMetaSoundSource>(nullptr, *(AssetPath + TEXT(".") + Name), nullptr, LOAD_NoWarn | LOAD_Quiet);
        McpMusicCheck::FWritten Written;
        if (!Sound || !McpMusicGraph::ReadBack(*Sound, Written, Error))
        {
            Self->SendAutomationError(Socket, RequestId, Sound ? Error : FString::Printf(TEXT("No MetaSound source at '%s' (assetPath)."), *AssetPath), Sound ? TEXT("INVALID_ARGUMENT") : TEXT("ASSET_NOT_FOUND"));
            return true;
        }
        McpMusicScore::FScore Score;
        if (!ReadQuantum(Payload, Score, Error))
        {
            Self->SendAutomationError(Socket, RequestId, Error, TEXT("INVALID_ARGUMENT"));
            return true;
        }
        // The clock's tempo from the score's own clock: its period is the quantum.
        const double QuantumS = double(float(Written.PeriodS));
        const double Bpm = 60.0 * Score.QuantumBeats / FMath::Max(QuantumS, 1e-6);
        FString ClockName = TEXT("MCP_Music");
        Payload->TryGetStringField(TEXT("clockName"), ClockName);
        UQuartzSubsystem* Quartz = UQuartzSubsystem::Get(World);
        if (!Quartz)
        {
            Self->SendAutomationError(Socket, RequestId, TEXT("This world has no Quartz subsystem."), TEXT("NOT_AVAILABLE"));
            return true;
        }
        FQuartzClockSettings Settings;
        Settings.TimeSignature.NumBeats = Score.BeatsPerBar;
        Settings.TimeSignature.BeatType = EQuartzTimeSignatureQuantization::QuarterNote;
        UQuartzClockHandle* Clock = Quartz->CreateNewClock(World, FName(*ClockName), Settings, true);
        if (!Clock)
        {
            Self->SendAutomationError(Socket, RequestId, TEXT("Quartz made no clock (no audio device for this world)."), TEXT("NOT_AVAILABLE"));
            return true;
        }
        FQuartzQuantizationBoundary Now(EQuartzCommandQuantization::None);
        Clock->SetBeatsPerMinute(World, Now, FOnQuartzCommandEventBP(), Clock, float(Bpm));
        Clock->StartClock(World, Clock);
        UAudioComponent* Music = FindMusic(World, ActorName);
        if (!Music)
        {
            Music = CreateAudioComponentAtEditorLocation(World, Sound, FVector::ZeroVector, FRotator::ZeroRotator, ActorName);
        }
        if (!Music)
        {
            Self->SendAutomationError(Socket, RequestId, TEXT("Could not create the music's audio component."), TEXT("CREATE_FAILED"));
            return true;
        }
        Music->Stop();
        Music->SetSound(Sound);
        Music->bAllowSpatialization = false;
        if (Payload->TryGetNumberField(TEXT("state"), Number))
        {
            Music->SetIntParameter(StateParameter, int32(Number));
        }
        // Started on the clock's next bar, so the score's own clock (started with it) ticks on Quartz's bars.
        FQuartzQuantizationBoundary NextBar(EQuartzCommandQuantization::Bar, 1.f, EQuarztQuantizationReference::BarRelative, true);
        Music->PlayQuantized(World, Clock, NextBar, FOnQuartzCommandEventBP());
        // Quartz counts the bar in frames from its float BPM; the score's clock from its float period.
        const double Rate = Score.SampleRate;
        const double QuartzBar = 60.0 / double(float(Bpm)) * Score.BeatsPerBar * Rate;
        const double GraphBar = McpMusicCheck::EnginePeriodFrames(Written.PeriodS, Rate) * Score.BeatsPerBar / FMath::Max(1, Score.QuantumBeats);
        const double DriftMsPerHour = FMath::Abs(QuartzBar - GraphBar) * (3600.0 * Rate / GraphBar) / Rate * 1000.0;
        TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
        Resp->SetStringField(TEXT("clockName"), ClockName);
        Resp->SetNumberField(TEXT("bpm"), Round(double(float(Bpm)), 1e-4));
        Resp->SetNumberField(TEXT("beatsPerBar"), Score.BeatsPerBar);
        // The tempo and start are commands the audio renderer applies on its next buffer: set_music_state reads them back.
        Resp->SetNumberField(TEXT("barSeconds"), Round(QuartzBar / Rate, 1e-6));
        Resp->SetNumberField(TEXT("quartzDriftMsPerHour"), Round(DriftMsPerHour, 1e-4));
        Resp->SetStringField(TEXT("actorName"), Music->GetOwner() ? Music->GetOwner()->GetActorLabel() : ActorName);
        Resp->SetStringField(TEXT("startsOn"), TEXT("the next bar of the clock"));
        McpHandlerUtils::MarkNoAssetsChanged(Resp);
        const FString Message = FString::Printf(TEXT("%s plays on Quartz clock %s at %.3f BPM from its next bar; set_music_state changes the score on its quantum."), *Sound->GetName(), *ClockName,
                                                double(float(Bpm)));
        Resp->SetStringField(TEXT("message"), Message);
        Self->SendAutomationResponse(Socket, RequestId, true, Message, Resp);
        return true;
#else
        Self->SendAutomationError(Socket, RequestId, TEXT("Adaptive music is written and played with the MetaSound document builder of UE 5.5 or later."), TEXT("NOT_SUPPORTED_IN_VERSION"));
        return true;
#endif
    }

    McpMusicScore::FScore Score;
    double Bpm = 0.0;
    if (!ReadScore(Payload, !bAnalyze, Score, Bpm, Error, Code))
    {
        Self->SendAutomationError(Socket, RequestId, Error, Code);
        return true;
    }
    if (!McpMusicScore::Plan(Score, Bpm, Error))
    {
        Self->SendAutomationError(Socket, RequestId, Error, TEXT("ANALYSIS_FAILED"));
        return true;
    }
    TSharedPtr<FJsonObject> Resp = PlanJson(Score);
    if (bAnalyze)
    {
        McpHandlerUtils::MarkNoAssetsChanged(Resp);
        const FString Message = FString::Printf(TEXT("%d stems: %.3f BPM in %d, first downbeat at %.3f s, loops of %d bars."), Score.Stems.Num(), Score.Bpm(), Score.BeatsPerBar,
                                                Score.Beats.FirstDownbeatS, Score.Stems[Score.Reference].LoopBars);
        Resp->SetStringField(TEXT("message"), Message);
        Self->SendAutomationResponse(Socket, RequestId, true, Message, Resp);
        return true;
    }
#if MCP_HAS_MUSIC_GRAPH
    FString AssetPath = FString::Printf(TEXT("/Game/Audio/Music/MS_%s_Adaptive"), *FPaths::MakeValidFileName(FPaths::GetBaseFilename(Score.Stems[0].Path), TEXT('_')));
    Payload->TryGetStringField(TEXT("assetPath"), AssetPath);
    const FString Name = FPackageName::GetShortName(AssetPath);
    UMetaSoundSource* Sound = nullptr;
    FPlayed Played;
    if (bCompile)
    {
        FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Compile Adaptive Music")), EMcpMutationDurability::EditorStateOnly, TArray<UObject*>());
        const bool bExisted = LoadObject<UMetaSoundSource>(nullptr, *(AssetPath + TEXT(".") + Name), nullptr, LOAD_NoWarn | LOAD_Quiet) != nullptr;
        Sound = McpAcousticPlace::FindOrCreate<UMetaSoundSource>(FPackageName::GetLongPackagePath(AssetPath), Name, Error, Code);
        if (!Sound)
        {
            Self->SendAutomationError(Socket, RequestId, Error, Code.IsEmpty() ? FString(TEXT("CREATE_FAILED")) : Code);
            return true;
        }
        if (!bExisted)
        {
            TScriptInterface<IMetaSoundDocumentInterface> Document(Sound);
            FMetaSoundFrontendDocumentBuilder Builder(Document);
            Builder.InitDocument();
            FAssetRegistryModule::AssetCreated(Sound);
        }
        // Proved before it is saved: a proof that cannot run takes the write back, and a saved score is never replaced by it.
        const bool bWritten = McpMusicGraph::Write(*Sound, Score, Error);
        if (!bWritten || !Prove(*Sound, Score, Played, Error))
        {
            const FString Undone = McpAcousticPlace::TakeBack(Transaction, *Sound, !bExisted);
            Self->SendAutomationError(Socket, RequestId, Error + Undone, bWritten ? TEXT("RENDER_FAILED") : TEXT("WRITE_FAILED"));
            return true;
        }
        if (!McpAcousticPlace::SaveAll({Sound}, Error))
        {
            Self->SendAutomationError(Socket, RequestId, Error, TEXT("SAVE_FAILED"));
            return true;
        }
        Transaction.DescribeInto(Resp);
    }
    else
    {
        Sound = LoadObject<UMetaSoundSource>(nullptr, *(AssetPath + TEXT(".") + Name), nullptr, LOAD_NoWarn | LOAD_Quiet);
        if (!Sound)
        {
            Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("No MetaSound source at %s."), *AssetPath), TEXT("ASSET_NOT_FOUND"));
            return true;
        }
        McpHandlerUtils::MarkNoAssetsChanged(Resp);
        if (!Prove(*Sound, Score, Played, Error))
        {
            Self->SendAutomationError(Socket, RequestId, Error, TEXT("RENDER_FAILED"));
            return true;
        }
    }
    const int32 Failed = Played.Model.Failed + Played.Audit.Checked.Failed;
    Resp->SetObjectField(bCompile ? TEXT("proof") : TEXT("audit"), ProofJson(Played));
    Resp->SetStringField(TEXT("assetPath"), Sound->GetPathName());
    Resp->SetStringField(TEXT("stateInput"), TEXT("State"));
    const FString Message = FString::Printf(TEXT("%s: %d stems, %d states, %.3f BPM, changes on %d-beat quanta; %s %s (%d rules missed)."), *Sound->GetPathName(), Score.Stems.Num(),
                                            Score.States.Num(), Score.Bpm(), Score.QuantumBeats, bCompile ? TEXT("proof") : TEXT("audit"), Failed == 0 ? TEXT("pass") : TEXT("fail"), Failed);
    Resp->SetStringField(TEXT("message"), Message);
    Self->SendAutomationResponse(Socket, RequestId, true, Message, Resp);
    return true;
#else
    const FString Message = TEXT("The score is analyzed on every version; writing and playing it as a MetaSound needs the MetaSound document builder of UE 5.5 or later.");
    Self->SendAutomationResponse(Socket, RequestId, false, Message, Resp, TEXT("NOT_SUPPORTED_IN_VERSION"));
    return true;
#endif
}
} // namespace McpAudioHandlers
