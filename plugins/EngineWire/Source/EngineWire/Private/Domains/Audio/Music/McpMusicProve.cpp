// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Music/McpMusicSteps.h"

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

namespace McpMusicSteps
{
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
} // namespace McpMusicSteps
