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

#if MCP_HAS_MUSIC_GRAPH
static_assert(McpMusicCheck::MaxProofBytes == McpMetaSoundRender::HeldBudget, "a proof's renders are bounded by the shared render budget");
#endif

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
        if (!Stem.bWholeFile && Stem.bSeamMeasured)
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
namespace
{
// The graph read back, its Wave Players in the score's order: each matched to the stem it plays.
bool ReadPlayers(UMetaSoundSource& Sound, const McpMusicScore::FScore& Score, McpMusicCheck::FWritten& Written, FString& OutError)
{
    if (!McpMusicGraph::ReadBack(Sound, Written, OutError))
    {
        return false;
    }
    // Each player matched once: a second player of one wave is not the score's stem again.
    TArray<McpMusicCheck::FWrittenStem> Matched;
    TArray<bool> Taken;
    Taken.Init(false, Written.Stems.Num());
    for (const McpMusicScore::FStem& Stem : Score.Stems)
    {
        int32 Found = INDEX_NONE;
        for (int32 I = 0; I < Written.Stems.Num() && Found == INDEX_NONE; ++I)
        {
            Found = !Taken[I] && Written.Stems[I].WavePath == Stem.Path ? I : INDEX_NONE;
        }
        if (Found == INDEX_NONE)
        {
            McpMusicCheck::FWrittenStem Missing;
            Missing.WavePath = TEXT("(none)");
            Matched.Add(Missing);
            Written.Notes.Add(FString::Printf(TEXT("no Wave Player plays %s"), *Stem.Path));
        }
        else
        {
            Taken[Found] = true;
            Matched.Add(Written.Stems[Found]);
        }
    }
    if (Written.Stems.Num() > Score.Stems.Num())
    {
        Written.Notes.Add(FString::Printf(TEXT("%d Wave Players play stems the score does not have"), Written.Stems.Num() - Score.Stems.Num()));
    }
    Written.Stems = MoveTemp(Matched);
    return true;
}
} // namespace

bool BeginProve(UMetaSoundSource& Sound, FProving& Proving, TArray<McpMetaSoundRender::FJob>& OutJobs, FString& OutError)
{
    McpMusicScore::FScore& Score = Proving.Score;
    McpMusicCheck::FWritten Written;
    if (!ReadPlayers(Sound, Score, Written, OutError))
    {
        return false;
    }
    Proving.Rates = McpMetaSoundRender::RatesOf(Sound, Score.SampleRate);
    Proving.Block = Proving.Rates.BlockFrames;
    Proving.Requests = McpMusicCheck::Schedule(Score, Proving.Block, Proving.Frames);
    // The score plays every stem: a just-imported one is still built on a task and loaded, and the render starts once
    // each one's audio is in memory (McpMetaSoundRender), so no Wave Player starts late or is reseeked by a build.
    McpMetaSoundRender::FJob& Scored = OutJobs.Add_GetRef(McpMusicGraph::Job(Sound, Score.SampleRate, Proving.Frames, Proving.Requests));
    for (const McpMusicScore::FStem& Stem : Score.Stems)
    {
        Scored.Waves.Add(Stem.Wave);
    }
    // The audit explains the output by the stems as their Wave Players play them, not by the imported PCM: each stem
    // alone through a probe, rendered beside the score.
    for (const McpMusicScore::FStem& Stem : Score.Stems)
    {
        McpMetaSoundRender::FJob Probe;
        if (!McpMusicGraph::StemProbe(Stem, Proving.Frames, Probe, OutError))
        {
            return false;
        }
        OutJobs.Add(MoveTemp(Probe));
    }
    // The stems' audio, as imported, is read by the plan only: the audit takes them as played (TakeAsPlayed).
    for (McpMusicScore::FStem& Stem : Score.Stems)
    {
        Stem.Left.Empty();
        Stem.Right.Empty();
    }
    return true;
}

bool EndProve(UMetaSoundSource& Asset, FProving& Proving, TArray<McpMetaSoundRender::FRendered>&& Rendered, FPlayed& Out, FString& OutError)
{
    McpMusicScore::FScore& Score = Proving.Score;
    McpMusicCheck::FWritten Written;
    if (Rendered.Num() != Score.Stems.Num() + 1 || !ReadPlayers(Asset, Score, Written, OutError))
    {
        OutError = OutError.IsEmpty() ? FString(TEXT("The proof's renders did not all come back.")) : OutError;
        return false;
    }
    const McpMetaSoundRender::FRates Now = McpMetaSoundRender::RatesOf(Asset, Score.SampleRate);
    if (Now != Proving.Rates)
    {
        OutError = FString::Printf(TEXT("%s now renders at %d Hz in %d-frame blocks, not at the %d Hz in %d-frame blocks the score was proved at: its settings changed while it played. Run the call again."),
                                   *Asset.GetPathName(), Now.SampleRate, Now.BlockFrames, Proving.Rates.SampleRate, Proving.Rates.BlockFrames);
        return false;
    }
    // Every render must hold all the frames asked of it: one cut short is not padded with silence and read as music.
    for (int32 I = 0; I < Rendered.Num(); ++I)
    {
        if (Rendered[I].Left.Num() < Proving.Frames || Rendered[I].Right.Num() < Proving.Frames)
        {
            OutError = FString::Printf(TEXT("The %s render stopped after %d of the %d frames asked."), I == 0 ? TEXT("score's") : *FString::Printf(TEXT("stem %d's"), I - 1),
                                       FMath::Min(Rendered[I].Left.Num(), Rendered[I].Right.Num()), Proving.Frames);
            return false;
        }
    }
    Rendered[0].Left.SetNum(Proving.Frames);
    Rendered[0].Right.SetNum(Proving.Frames);
    Out.Block = Proving.Block;
    Out.Model = McpMusicCheck::ModelCheck(Written, Score, Out.Block);
    const TArray<float> Left = MoveTemp(Rendered[0].Left), Right = MoveTemp(Rendered[0].Right);
    Out.Seconds = Left.Num() / Score.SampleRate;
    for (int32 I = 0; I < Score.Stems.Num(); ++I)
    {
        McpMusicGraph::TakeAsPlayed(Score.Stems[I], MoveTemp(Rendered[I + 1]), Left.Num());
    }
    Out.Audit = McpMusicCheck::Audit(Written, Score, Out.Block, Proving.Requests, Left, Right);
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

UAudioComponent* FindMusic(AActor& Host, McpMusicCheck::FWritten& OutWritten)
{
    TInlineComponentArray<UAudioComponent*> Components(&Host);
    for (UAudioComponent* Component : Components)
    {
        UMetaSoundSource* Sound = Component ? Cast<UMetaSoundSource>(Component->Sound) : nullptr;
        McpMusicCheck::FWritten Written;
        FString Ignored;
        if (Sound && McpMusicGraph::ReadBack(*Sound, Written, Ignored) && Written.bHasState)
        {
            OutWritten = MoveTemp(Written);
            return Component;
        }
    }
    return nullptr;
}
#endif
} // namespace McpMusicSteps
