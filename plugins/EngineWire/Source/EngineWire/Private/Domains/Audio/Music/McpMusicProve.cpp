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

bool BeginProve(UMetaSoundSource& Sound, FProving& Proving, TArray<McpMetaSoundRender::FJob>& OutJobs, FString& OutError, FString& OutCode)
{
    McpMusicScore::FScore& Score = Proving.Score;
    OutCode = TEXT("INVALID_ARGUMENT"); // no adaptive score to play, as play_adaptive_music refuses one
    if (!ReadPlayers(Sound, Score, Proving.Written, OutError))
    {
        return false;
    }
    OutCode = TEXT("RENDER_FAILED");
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

bool Measure(FProving& Proving, TArray<McpMetaSoundRender::FRendered>&& Rendered, FPlayed& Out, FString& OutError)
{
    McpMusicScore::FScore& Score = Proving.Score;
    if (Rendered.Num() != Score.Stems.Num() + 1)
    {
        OutError = TEXT("The proof's renders did not all come back.");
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
    Out.Model = McpMusicCheck::ModelCheck(Proving.Written, Score, Out.Block);
    const TArray<float> Left = MoveTemp(Rendered[0].Left), Right = MoveTemp(Rendered[0].Right);
    Out.Seconds = Left.Num() / Score.SampleRate;
    for (int32 I = 0; I < Score.Stems.Num(); ++I)
    {
        McpMusicGraph::TakeAsPlayed(Score.Stems[I], MoveTemp(Rendered[I + 1]), Left.Num());
    }
    Out.Audit = McpMusicCheck::Audit(Proving.Written, Score, Out.Block, Proving.Requests, Left, Right);
    return true;
}

bool StillProved(UMetaSoundSource& Asset, const FProving& Proving, bool bWritten, FString& OutError, FString& OutCode)
{
    OutCode = TEXT("RENDER_FAILED");
    const McpMetaSoundRender::FRates Now = McpMetaSoundRender::RatesOf(Asset, Proving.Score.SampleRate);
    if (Now != Proving.Rates)
    {
        OutError = FString::Printf(TEXT("%s now renders at %d Hz in %d-frame blocks, not at the %d Hz in %d-frame blocks the score was proved at: its settings changed while it played. Run the call again."),
                                   *Asset.GetPathName(), Now.SampleRate, Now.BlockFrames, Proving.Rates.SampleRate, Proving.Rates.BlockFrames);
        return false;
    }
    McpMusicCheck::FWritten Written;
    FString Why;
    if (ReadPlayers(Asset, Proving.Score, Written, Why) && McpMusicCheck::SameGraph(Written, Proving.Written))
    {
        return true;
    }
    Why = Why.IsEmpty() ? FString() : FString::Printf(TEXT(" (%s)"), *Why);
    OutCode = bWritten ? TEXT("WRITE_FAILED") : TEXT("RENDER_FAILED");
    OutError = bWritten ? FString::Printf(TEXT("%s, once written, reads back unlike the graph the proof played%s: its document keeps something the write does not replace."), *Asset.GetPathName(), *Why)
                        : FString::Printf(TEXT("%s's graph changed while it played%s: the proof no longer describes it. Run the call again."), *Asset.GetPathName(), *Why);
    return false;
}

TArray<FHeldStem> HoldStems(const McpMusicScore::FScore& Score)
{
    TArray<FHeldStem> Out;
    for (const McpMusicScore::FStem& Stem : Score.Stems)
    {
        FHeldStem& Held = Out.AddDefaulted_GetRef();
        Held.Wave.Reset(Stem.Wave);
        Held.Path = Stem.Wave ? Stem.Wave->GetPathName() : Stem.Path;
        Held.Data = Stem.Wave ? Stem.Wave->CompressedDataGuid : FGuid();
    }
    return Out;
}

bool SameStems(const TArray<FHeldStem>& Stems, FString& OutError, FString& OutCode)
{
    for (const FHeldStem& Each : Stems)
    {
        const USoundWave* Now = FindObject<USoundWave>(nullptr, *Each.Path);
        const bool bGone = !IsValid(Now), bOther = !bGone && Now != Each.Wave.Get();
        if (bGone || bOther || Now->CompressedDataGuid != Each.Data)
        {
            OutError = FString::Printf(TEXT("%s was %s while the proof played: the proof no longer describes it. Run the call again."), *Each.Path,
                                       bGone ? TEXT("deleted") : bOther ? TEXT("reloaded or replaced") : TEXT("reimported or changed"));
            OutCode = bGone ? TEXT("ASSET_NOT_FOUND") : TEXT("RENDER_FAILED");
            return false;
        }
    }
    return true;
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
