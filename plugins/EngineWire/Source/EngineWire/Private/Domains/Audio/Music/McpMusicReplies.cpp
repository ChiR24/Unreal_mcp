// Copyright (c) 2025 EngineWire Contributors

// The music actions' replies: the score as planned, and the proof's rules and verdicts.

#include "Domains/Audio/Music/McpMusicSteps.h"

#include "Domains/Audio/McpAudioPrivate.h"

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
        // Only a rule that does not count toward the verdict says so.
        if (Rule.bAdvisory)
        {
            Each->SetBoolField(TEXT("advisory"), true);
        }
        if (Rule.bInconclusive)
        {
            Each->SetBoolField(TEXT("inconclusive"), true);
        }
        Out.Add(MakeShared<FJsonValueObject>(Each));
    }
    return Out;
}

FString MissedText(const FPlayed& Played)
{
    const int32 Failed = Played.Model.Failed + Played.Audit.Checked.Failed, Advised = Played.Model.Advised + Played.Audit.Checked.Advised;
    const int32 Inconclusive = Played.Model.Inconclusive + Played.Audit.Checked.Inconclusive;
    FString Out = FString::Printf(TEXT("(%d rules missed"), Failed);
    Out += Advised ? FString::Printf(TEXT("; %d advisory missed"), Advised) : FString();
    Out += Inconclusive ? FString::Printf(TEXT("; %d inconclusive"), Inconclusive) : FString();
    return Out + TEXT(")");
}

const TCHAR* ProofVerdict(const FPlayed& Played)
{
    return McpMusicCheck::Verdict(Played.Model.Failed + Played.Audit.Checked.Failed, Played.Model.Inconclusive + Played.Audit.Checked.Inconclusive);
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
TSharedPtr<FJsonObject> ProofJson(const FPlayed& Played)
{
    TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetStringField(TEXT("verdict"), ProofVerdict(Played));
    // Advisory rules missed (no verdict counts them), and the rules with nothing to measure (no verdict passes with one).
    Out->SetNumberField(TEXT("advisoriesMissed"), Played.Model.Advised + Played.Audit.Checked.Advised);
    Out->SetNumberField(TEXT("inconclusive"), Played.Model.Inconclusive + Played.Audit.Checked.Inconclusive);
    TSharedPtr<FJsonObject> Model = MakeShared<FJsonObject>();
    Model->SetStringField(TEXT("verdict"), McpMusicCheck::Verdict(Played.Model.Failed, Played.Model.Inconclusive));
    Model->SetNumberField(TEXT("configurations"), Played.Model.Configurations);
    Model->SetNumberField(TEXT("clockDriftMsPerHour"), Round(Played.Model.ClockDriftMsPerHour, 1e-4));
    Model->SetArrayField(TEXT("rules"), RulesJson(Played.Model.Rules));
    Out->SetObjectField(TEXT("modelCheck"), Model);
    TSharedPtr<FJsonObject> Render = MakeShared<FJsonObject>();
    Render->SetStringField(TEXT("verdict"), McpMusicCheck::Verdict(Played.Audit.Checked.Failed, Played.Audit.Checked.Inconclusive));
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
#endif
} // namespace McpMusicSteps
