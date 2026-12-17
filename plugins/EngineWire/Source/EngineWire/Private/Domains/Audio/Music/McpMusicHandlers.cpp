// Copyright (c) 2025 EngineWire Contributors

// analyze_music, compile_adaptive_music, audit_adaptive_music, play_adaptive_music and set_music_state: an adaptive
// score from stems and states (McpMusicScore, on Ellis's beat tracker), written as a looping stereo MetaSound whose
// state changes wait for the bar (McpMusicGraph), proven by a model check of the graph read back and by a render with
// scripted state changes (McpMusicCheck) played from the core ticker (McpMusicCompile), and played on a Quartz clock
// at the score's tempo, meter and quantum as compiled (KeepTiming), started on its bar.

#include "Domains/Audio/McpAudioPrivate.h"
#include "Domains/Audio/Modal/McpAudioGuards.h"
#include "Domains/Audio/Music/McpBeatTrack.h"
#include "Domains/Audio/Music/McpMusicCheck.h"
#include "Domains/Audio/Music/McpMusicGraph.h"
#include "Domains/Audio/Music/McpMusicScore.h"
#include "Domains/Audio/Music/McpMusicSteps.h"
#include "Foundation/McpScopedEditorTransaction.h"

#include "Components/AudioComponent.h"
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
    FString Error, Code;
    if (bPlay || bState)
    {
        // Only these two reach the level (analyze, compile and audit read stems and write or play an asset):
        // play_adaptive_music places its actor in the open level, which must be the caller's to change.
        UWorld* World = bPlay ? McpAudioOwnLevelOrReply(Self, Socket, RequestId) : McpAudioEditorWorldOrReply(Self, Socket, RequestId);
        if (!World)
        {
            return true;
        }
#if MCP_HAS_MUSIC_GRAPH
        FString ActorName = TEXT("MCP_AdaptiveMusic");
        Payload->TryGetStringField(TEXT("actorName"), ActorName);
        McpMusicCheck::FWritten Written;
        int32 State = 0;
        AActor* Host = FindActorByNameInWorldForMcp(World, ActorName, true);
        if (bState)
        {
            if (!Host)
            {
                Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("No adaptive music actor '%s' (play_adaptive_music starts one)."), *ActorName), TEXT("ACTOR_NOT_FOUND"));
                return true;
            }
            // The component that plays an adaptive score, whose clock latches State: held to the states it holds (past
            // them its gain tables keep their last rows, and the mix would not change).
            UAudioComponent* Music = FindMusic(*Host, Written);
            if (!Music)
            {
                Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s plays no adaptive score (a MetaSound source with an Int32 State input): there is no state to change."), *ActorName),
                                          TEXT("INVALID_ARGUMENT"));
                return true;
            }
            if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(Music->Sound))
            {
                Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("The score %s plays is outside this caller's paths. Nothing was changed."), *ActorName), TEXT("PATH_NOT_PERMITTED"));
                return true;
            }
            if (!McpMusicCheck::ClockDrives(Written, Error) || !ReadState(Payload, Written, State, Error))
            {
                Self->SendAutomationError(Socket, RequestId, Error, TEXT("INVALID_ARGUMENT"));
                return true;
            }
            Music->SetIntParameter(StateParameter, State);
            TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
            Resp->SetNumberField(TEXT("state"), State);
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
            const FString Message = FString::Printf(TEXT("State %d requested of %s; the score changes on its next quantum."), State, *ActorName);
            Resp->SetStringField(TEXT("message"), Message);
            Self->SendAutomationResponse(Socket, RequestId, true, Message, Resp);
            return true;
        }
        FString AssetPath;
        Payload->TryGetStringField(TEXT("assetPath"), AssetPath);
        // The object path compile_adaptive_music returns, or its package.
        AssetPath = AssetPath.Contains(TEXT(".")) ? FPackageName::ObjectPathToPackageName(AssetPath) : AssetPath;
        const FString Name = FPackageName::GetShortName(AssetPath);
        UMetaSoundSource* Sound = AssetPath.IsEmpty() ? nullptr : LoadObject<UMetaSoundSource>(nullptr, *(AssetPath + TEXT(".") + Name), nullptr, LOAD_NoWarn | LOAD_Quiet);
        if (!Sound)
        {
            Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("No MetaSound source at '%s' (assetPath)."), *AssetPath), TEXT("ASSET_NOT_FOUND"));
            return true;
        }
        // What plays must be the caller's to read: the source a redirector at assetPath leads to, and every Sound Wave
        // its graph plays.
        if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(Sound))
        {
            Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("The MetaSound at %s is outside this caller's paths. Nothing was played."), *AssetPath), TEXT("PATH_NOT_PERMITTED"));
            return true;
        }
        if (!McpAudioGuards::PermitsPlaying(McpMusicGraph::Job(*Sound, 48000.0, 1, TArray<McpMusicCheck::FRequest>()), Error))
        {
            Self->SendAutomationError(Socket, RequestId, Error, TEXT("PATH_NOT_PERMITTED"));
            return true;
        }
        // A score whose clock On Play starts (its period is the quantum the Quartz clock is set from), with every State
        // table latched on it; a start state held to the states it holds.
        const bool bStartState = Payload->HasField(TEXT("state"));
        if (!McpMusicGraph::ReadBack(*Sound, Written, Error) || !Written.bHasState || !McpMusicCheck::ClockDrives(Written, Error) ||
            (bStartState && !ReadState(Payload, Written, State, Error)))
        {
            Self->SendAutomationError(Socket, RequestId, Written.bHasState || !Error.IsEmpty() ? Error : FString::Printf(TEXT("%s has no Int32 State input: it is no adaptive score."), *AssetPath),
                                      TEXT("INVALID_ARGUMENT"));
            return true;
        }
        // The meter and quantum the score was compiled with; the clock's tempo from the score's own clock, whose period
        // is that quantum.
        McpMusicScore::FScore Score;
        if (!PlayTiming(*Sound, Payload, Written.PeriodS, Score, Error))
        {
            Self->SendAutomationError(Socket, RequestId, Error, TEXT("INVALID_ARGUMENT"));
            return true;
        }
        const double QuantumS = double(float(Written.PeriodS)); // finite and positive (ClockDrives)
        const double Bpm = 60.0 * Score.QuantumBeats / QuantumS;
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
        // The actor's component that plays an adaptive score already; an actor that plays none is given a new audio
        // component for it (the sound and settings it has are its own, and left as they are), and no actor a new one.
        // Undo takes back the component or actor made and what was set on it.
        FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Play Adaptive Music")), EMcpMutationDurability::EditorStateOnly, TArray<UObject*>());
        McpMusicCheck::FWritten Before;
        UAudioComponent* Music = Host ? FindMusic(*Host, Before) : nullptr;
        if (!Music && Host)
        {
            Host->Modify();
            Music = CreateRegisteredAudioComponent(Host, Sound, FVector::ZeroVector, FRotator::ZeroRotator);
        }
        else if (!Music)
        {
            Music = CreateAudioComponentAtEditorLocation(World, Sound, FVector::ZeroVector, FRotator::ZeroRotator, ActorName);
        }
        if (!Music)
        {
            Transaction.TakeBack(); // an actor or root made before the component failed goes with it
            Self->SendAutomationError(Socket, RequestId, TEXT("Could not create the music's audio component."), TEXT("CREATE_FAILED"));
            return true;
        }
        Music->Modify();
        Music->Stop();
        Music->SetSound(Sound);
        Music->bAllowSpatialization = false;
        // A replay starts where it is asked to, or in the score's own initial state: never in one an earlier start set.
        const int32 StartState = bStartState ? State : Written.StateDefault;
        Music->SetIntParameter(StateParameter, StartState);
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
        Resp->SetNumberField(TEXT("state"), StartState);
        // The score is played, not changed; what changed in the level is the transaction's to describe.
        McpHandlerUtils::MarkNoAssetsChanged(Resp);
        Transaction.DescribeInto(Resp);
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
    // The object path compile returns names the same source as its package.
    AssetPath = AssetPath.Contains(TEXT(".")) ? FPackageName::ObjectPathToPackageName(AssetPath) : AssetPath;
    if (bAudit)
    {
        McpHandlerUtils::MarkNoAssetsChanged(Resp);
    }
    // Proved from the core ticker and answered once the renders are in (McpMusicCompile.cpp): the game thread is not held.
    ProveLater(Self, RequestId, Socket, TEXT("manage_audio ") + Lower, bCompile, AssetPath, Payload, Resp, MoveTemp(Score));
    return true;
#else
    const FString Message = TEXT("The score is analyzed on every version; writing and playing it as a MetaSound needs the MetaSound document builder of UE 5.5 or later.");
    Self->SendAutomationResponse(Socket, RequestId, false, Message, Resp, TEXT("NOT_SUPPORTED_IN_VERSION"));
    return true;
#endif
}
} // namespace McpAudioHandlers
