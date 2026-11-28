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

#include "Components/AudioComponent.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetSaveRegistry.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include "Quartz/AudioMixerClockHandle.h"
#include "Quartz/QuartzSubsystem.h"
#include "Sound/SoundWave.h"

namespace McpAudioHandlers
{
namespace
{
const FName StateParameter(TEXT("State"));

USoundWave* LoadWave(const FString& Path)
{
    const FString Object = Path.Contains(TEXT(".")) ? Path : Path + TEXT(".") + FPackageName::GetShortName(Path);
    return LoadObject<USoundWave>(nullptr, *Object, nullptr, LOAD_NoWarn | LOAD_Quiet);
}

// The quantum: "beat", "bar" (default) or "phrase" (phraseBars bars).
bool ReadQuantum(const TSharedPtr<FJsonObject>& Payload, McpMusicScore::FScore& Score, FString& OutError)
{
    double Number = 0.0;
    if (Payload->TryGetNumberField(TEXT("beatsPerBar"), Number))
    {
        Score.BeatsPerBar = FMath::Clamp(int32(Number), 1, 16);
    }
    FString Quantum = TEXT("bar");
    Payload->TryGetStringField(TEXT("quantum"), Quantum);
    int32 PhraseBars = 4;
    if (Payload->TryGetNumberField(TEXT("phraseBars"), Number))
    {
        PhraseBars = FMath::Clamp(int32(Number), 1, 64);
    }
    if (Quantum.Equals(TEXT("beat"), ESearchCase::IgnoreCase))
    {
        Score.QuantumBeats = 1;
    }
    else if (Quantum.Equals(TEXT("bar"), ESearchCase::IgnoreCase))
    {
        Score.QuantumBeats = Score.BeatsPerBar;
    }
    else if (Quantum.Equals(TEXT("phrase"), ESearchCase::IgnoreCase))
    {
        Score.QuantumBeats = Score.BeatsPerBar * PhraseBars;
    }
    else
    {
        OutError = FString::Printf(TEXT("quantum '%s' is not beat, bar or phrase."), *Quantum);
        return false;
    }
    if (Payload->TryGetNumberField(TEXT("crossfadeBeats"), Number))
    {
        Score.FadeBeats = FMath::Max(0.0, Number);
    }
    if (Score.FadeBeats > Score.QuantumBeats)
    {
        OutError = FString::Printf(TEXT("crossfadeBeats %.2f is longer than the quantum (%d beats): a fade must end before the next change can land."), Score.FadeBeats,
                                   Score.QuantumBeats);
        return false;
    }
    return true;
}

// stems (Sound Wave paths, the order of each state's gains), states [{name, gains}], initialState (name or index).
bool ReadScore(const TSharedPtr<FJsonObject>& Payload, bool bStates, McpMusicScore::FScore& Score, double& OutBpm, FString& OutError, FString& OutCode)
{
    OutCode = TEXT("INVALID_ARGUMENT");
    const TArray<TSharedPtr<FJsonValue>>* Stems = nullptr;
    if (!Payload->TryGetArrayField(TEXT("stems"), Stems) || !Stems || Stems->Num() == 0)
    {
        OutError = TEXT("stems (Sound Wave asset paths of one piece's stems) is required.");
        return false;
    }
    if (Stems->Num() > 16)
    {
        OutError = TEXT("At most 16 stems.");
        return false;
    }
    for (const TSharedPtr<FJsonValue>& Value : *Stems)
    {
        const FString Path = Value->AsString();
        USoundWave* Wave = LoadWave(Path);
        if (!Wave)
        {
            OutError = FString::Printf(TEXT("No Sound Wave at %s."), *Path);
            OutCode = TEXT("ASSET_NOT_FOUND");
            return false;
        }
        McpMusicScore::FStem Stem;
        if (!McpMusicScore::LoadStem(Wave, Stem, OutError))
        {
            return false;
        }
        Score.Stems.Add(MoveTemp(Stem));
    }
    if (!ReadQuantum(Payload, Score, OutError))
    {
        return false;
    }
    OutBpm = 0.0;
    Payload->TryGetNumberField(TEXT("bpm"), OutBpm);
    if (OutBpm != 0.0 && (OutBpm < 30.0 || OutBpm > 300.0))
    {
        OutError = TEXT("bpm, when given, is between 30 and 300.");
        return false;
    }
    if (!bStates)
    {
        return true;
    }
    const TArray<TSharedPtr<FJsonValue>>* States = nullptr;
    if (!Payload->TryGetArrayField(TEXT("states"), States) || !States || States->Num() == 0)
    {
        OutError = TEXT("states ([{name, gains: one per stem}]) is required.");
        return false;
    }
    for (const TSharedPtr<FJsonValue>& Value : *States)
    {
        const TSharedPtr<FJsonObject>* Object = nullptr;
        if (!Value->TryGetObject(Object) || !Object)
        {
            OutError = TEXT("Each state is {name, gains}.");
            return false;
        }
        McpMusicScore::FState State;
        (*Object)->TryGetStringField(TEXT("name"), State.Name);
        if (State.Name.IsEmpty())
        {
            State.Name = FString::Printf(TEXT("State%d"), Score.States.Num());
        }
        const TArray<TSharedPtr<FJsonValue>>* Gains = nullptr;
        if (!(*Object)->TryGetArrayField(TEXT("gains"), Gains) || !Gains || Gains->Num() != Score.Stems.Num())
        {
            OutError = FString::Printf(TEXT("State %s needs gains with one number per stem (%d)."), *State.Name, Score.Stems.Num());
            return false;
        }
        for (const TSharedPtr<FJsonValue>& Gain : *Gains)
        {
            const double G = Gain->AsNumber();
            if (G < 0.0 || G > 4.0)
            {
                OutError = FString::Printf(TEXT("State %s has a gain %.3f outside 0..4 (linear)."), *State.Name, G);
                return false;
            }
            State.Gains.Add(G);
        }
        for (const McpMusicScore::FState& Other : Score.States)
        {
            if (Other.Name.Equals(State.Name, ESearchCase::IgnoreCase))
            {
                OutError = FString::Printf(TEXT("Two states are named %s."), *State.Name);
                return false;
            }
        }
        Score.States.Add(MoveTemp(State));
    }
    Score.Initial = 0;
    if (const TSharedPtr<FJsonValue> Initial = Payload->TryGetField(TEXT("initialState")))
    {
        if (Initial->Type == EJson::Number)
        {
            Score.Initial = int32(Initial->AsNumber());
        }
        else
        {
            Score.Initial = Score.States.IndexOfByPredicate([&](const McpMusicScore::FState& Each) { return Each.Name.Equals(Initial->AsString(), ESearchCase::IgnoreCase); });
        }
        if (!Score.States.IsValidIndex(Score.Initial))
        {
            OutError = TEXT("initialState names no state.");
            return false;
        }
    }
    return true;
}

TArray<TSharedPtr<FJsonValue>> RulesJson(const TArray<McpMusicCheck::FRule>& Rules)
{
    TArray<TSharedPtr<FJsonValue>> Out;
    for (const McpMusicCheck::FRule& Rule : Rules)
    {
        TSharedPtr<FJsonObject> Each = MakeShared<FJsonObject>();
        Each->SetStringField(TEXT("rule"), Rule.Name);
        Each->SetBoolField(TEXT("pass"), Rule.bPass);
        Each->SetStringField(TEXT("detail"), Rule.Detail);
        Out.Add(MakeShared<FJsonValueObject>(Each));
    }
    return Out;
}

double Round(double Value, double Step)
{
    return FMath::RoundToDouble(Value / Step) * Step;
}

TSharedPtr<FJsonObject> PlanJson(const McpMusicScore::FScore& Score)
{
    TSharedPtr<FJsonObject> Out = McpHandlerUtils::CreateResultObject();
    const McpBeatTrack::FBeats& B = Score.Beats;
    TSharedPtr<FJsonObject> Tempo = MakeShared<FJsonObject>();
    Tempo->SetNumberField(TEXT("bpm"), Round(Score.BarFrames > 0.0 ? Score.Bpm() : B.Bpm, 1e-4));
    Tempo->SetNumberField(TEXT("beatsBpm"), Round(B.Bpm, 1e-4));
    Tempo->SetNumberField(TEXT("autocorrelationBpm"), Round(B.TempoBpm, 1e-3));
    Tempo->SetBoolField(TEXT("triple"), B.bTriple);
    Tempo->SetNumberField(TEXT("beatsPerBar"), Score.BeatsPerBar);
    Tempo->SetNumberField(TEXT("beats"), B.Beats.Num());
    Tempo->SetNumberField(TEXT("firstBeatS"), Round(B.FirstBeatS, 1e-5));
    Tempo->SetNumberField(TEXT("firstDownbeatS"), Round(B.FirstDownbeatS, 1e-5));
    Tempo->SetNumberField(TEXT("jitterMs"), Round(1000.0 * B.JitterS, 0.01));
    Tempo->SetNumberField(TEXT("downbeatContrast"), Round(B.DownbeatContrast, 1e-3));
    if (Score.BarFrames > 0.0)
    {
        Tempo->SetNumberField(TEXT("barSeconds"), Round(Score.BarFrames / Score.SampleRate, 1e-7));
    }
    Out->SetObjectField(TEXT("tempo"), Tempo);
    TArray<TSharedPtr<FJsonValue>> Stems;
    for (const McpMusicScore::FStem& Stem : Score.Stems)
    {
        TSharedPtr<FJsonObject> Each = MakeShared<FJsonObject>();
        Each->SetStringField(TEXT("path"), Stem.Path);
        Each->SetNumberField(TEXT("seconds"), Round(Stem.Frames / Score.SampleRate, 1e-4));
        Each->SetNumberField(TEXT("loopStartS"), Round(Stem.StartFrame / Score.SampleRate, 1e-5));
        Each->SetNumberField(TEXT("loopBars"), Stem.LoopBars);
        Each->SetNumberField(TEXT("loopFrames"), Stem.LoopFrames);
        Each->SetBoolField(TEXT("wholeFile"), Stem.bWholeFile);
        if (!Stem.bWholeFile)
        {
            Each->SetNumberField(TEXT("seamCorrelation"), Round(Stem.SeamCorrelation, 1e-4));
        }
        Stems.Add(MakeShared<FJsonValueObject>(Each));
    }
    Out->SetArrayField(TEXT("stems"), Stems);
    Out->SetNumberField(TEXT("sampleRate"), Score.SampleRate);
    if (Score.BarFrames > 0.0)
    {
        TSharedPtr<FJsonObject> Quantum = MakeShared<FJsonObject>();
        Quantum->SetNumberField(TEXT("beats"), Score.QuantumBeats);
        Quantum->SetNumberField(TEXT("seconds"), Round(Score.QuantumSeconds(), 1e-6));
        Quantum->SetNumberField(TEXT("crossfadeSeconds"), Round(Score.FadeSeconds(), 1e-6));
        Out->SetObjectField(TEXT("quantum"), Quantum);
    }
    return Out;
}

struct FPlayed
{
    McpMusicCheck::FChecked Model;
    McpMusicCheck::FAudit Audit;
    int32 Block = 0;
    double Seconds = 0.0;
};

#if MCP_HAS_MUSIC_GRAPH
// The model check of the graph read back, then the render with scripted requests and its audit.
bool Prove(UMetaSoundSource& Sound, const McpMusicScore::FScore& Score, FPlayed& Out, FString& OutError)
{
    // Each stem's playable data built now, in the runtime format: a just-imported wave builds it on a task, and a
    // build that finishes while a render plays republishes the wave and reseeks its player mid-render.
    for (const McpMusicScore::FStem& Stem : Score.Stems)
    {
        if (Stem.Wave && !Stem.Wave->GetCompressedData(Stem.Wave->GetRuntimeFormat()))
        {
            OutError = FString::Printf(TEXT("%s has no %s data to play."), *Stem.Path, *Stem.Wave->GetRuntimeFormat().ToString());
            return false;
        }
    }
    McpMusicCheck::FWritten Written;
    if (!McpMusicGraph::ReadBack(Sound, Written, OutError))
    {
        return false;
    }
    // The score's stems in the graph's order: each Wave Player matched to the stem it plays.
    McpMusicScore::FScore Ordered = Score;
    TArray<McpMusicCheck::FWrittenStem> Matched;
    for (const McpMusicScore::FStem& Stem : Score.Stems)
    {
        const int32 Found = Written.Stems.IndexOfByPredicate([&](const McpMusicCheck::FWrittenStem& Each) { return Each.WavePath == Stem.Path; });
        if (Found == INDEX_NONE)
        {
            McpMusicCheck::FWrittenStem Missing;
            Missing.WavePath = TEXT("(none)");
            Matched.Add(Missing);
            Written.Notes.Add(FString::Printf(TEXT("no Wave Player plays %s"), *Stem.Path));
        }
        else
        {
            Matched.Add(Written.Stems[Found]);
        }
    }
    if (Written.Stems.Num() > Score.Stems.Num())
    {
        Written.Notes.Add(FString::Printf(TEXT("%d Wave Players play stems the score does not have"), Written.Stems.Num() - Score.Stems.Num()));
    }
    Written.Stems = MoveTemp(Matched);
    Out.Block = McpMusicGraph::BlockFrames(Sound, Score.SampleRate);
    Out.Model = McpMusicCheck::ModelCheck(Written, Ordered, Out.Block);
    int32 Frames = 0;
    const TArray<McpMusicCheck::FRequest> Requests = McpMusicCheck::Schedule(Score, Out.Block, Frames);
    TArray<float> Left, Right;
    if (!McpMusicGraph::Render(Sound, Score.SampleRate, Frames, Requests, Left, Right, OutError))
    {
        return false;
    }
    Out.Seconds = Left.Num() / Score.SampleRate;
    // The audit explains the output by the stems as their Wave Players play them, not by the imported PCM.
    McpMusicScore::FScore Played = Ordered;
    for (McpMusicScore::FStem& Stem : Played.Stems)
    {
        if (!McpMusicGraph::DecodeAsPlayed(Stem, Left.Num(), OutError))
        {
            return false;
        }
    }
    Out.Audit = McpMusicCheck::Audit(Written, Played, Out.Block, Requests, Left, Right);
    return true;
}

TSharedPtr<FJsonObject> ProofJson(const FPlayed& Played)
{
    TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    const int32 Failed = Played.Model.Failed + Played.Audit.Checked.Failed;
    Out->SetStringField(TEXT("verdict"), Failed == 0 ? TEXT("pass") : TEXT("fail"));
    TSharedPtr<FJsonObject> Model = MakeShared<FJsonObject>();
    Model->SetStringField(TEXT("verdict"), Played.Model.Failed == 0 ? TEXT("pass") : TEXT("fail"));
    Model->SetNumberField(TEXT("configurations"), Played.Model.Configurations);
    Model->SetNumberField(TEXT("clockDriftMsPerHour"), Round(Played.Model.ClockDriftMsPerHour, 1e-4));
    Model->SetArrayField(TEXT("rules"), RulesJson(Played.Model.Rules));
    Out->SetObjectField(TEXT("modelCheck"), Model);
    TSharedPtr<FJsonObject> Render = MakeShared<FJsonObject>();
    Render->SetStringField(TEXT("verdict"), Played.Audit.Checked.Failed == 0 ? TEXT("pass") : TEXT("fail"));
    Render->SetNumberField(TEXT("seconds"), Round(Played.Seconds, 1e-3));
    Render->SetNumberField(TEXT("blockFrames"), Played.Block);
    Render->SetNumberField(TEXT("latencyFrames"), Played.Audit.LatencyFrames);
    Render->SetNumberField(TEXT("worstGainError"), Round(Played.Audit.WorstGainError, 1e-5));
    Render->SetNumberField(TEXT("worstLandingMs"), Round(Played.Audit.WorstLandingMs, 1e-3));
    Render->SetNumberField(TEXT("residualShare"), Played.Audit.ResidualShare);
    Render->SetNumberField(TEXT("playedBpm"), Round(Played.Audit.PlayedBpm, 1e-4));
    Render->SetNumberField(TEXT("peakDb"), Round(Played.Audit.PeakDb, 0.01));
    Render->SetNumberField(TEXT("seamsCrossed"), Played.Audit.SeamsCrossed);
    Render->SetArrayField(TEXT("rules"), RulesJson(Played.Audit.Checked.Rules));
    Out->SetObjectField(TEXT("render"), Render);
    return Out;
}

UAudioComponent* FindMusic(UWorld* World, const FString& ActorName)
{
    AActor* Actor = World ? FindActorByNameInWorldForMcp(World, ActorName, true) : nullptr;
    return Actor ? Actor->FindComponentByClass<UAudioComponent>() : nullptr;
}
#endif
} // namespace

bool HandleMusicActions(UEngineWireSubsystem* Self, const FString& RequestId, const FString& Lower, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const bool bAnalyze = Lower == TEXT("analyze_music"), bCompile = Lower == TEXT("compile_adaptive_music"), bAudit = Lower == TEXT("audit_adaptive_music");
    const bool bPlay = Lower == TEXT("play_adaptive_music"), bState = Lower == TEXT("set_music_state");
    if (!bAnalyze && !bCompile && !bAudit && !bPlay && !bState)
    {
        return false;
    }
    UWorld* World = McpAudioEditorWorldOrReply(Self, Socket, RequestId);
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
        if (!McpMusicGraph::Write(*Sound, Score, Error))
        {
            Self->SendAutomationError(Socket, RequestId, Error, TEXT("WRITE_FAILED"));
            return true;
        }
        SaveLoadedAssetThrottled(Sound, true);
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
    }
    FPlayed Played;
    if (!Prove(*Sound, Score, Played, Error))
    {
        Self->SendAutomationError(Socket, RequestId, Error, TEXT("RENDER_FAILED"));
        return true;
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
