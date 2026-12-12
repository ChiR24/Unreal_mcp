// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Soundscape/McpSweetenerSteps.h"

#include "Domains/Audio/Soundscape/McpSoundscape.h"

#include "Components/AudioComponent.h"
#include "Domains/Audio/Music/McpMusicGraph.h"
#include "Domains/Audio/Music/McpMusicSteps.h"
#include "EngineUtils.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Sound/AmbientSound.h"
#include "Sound/SoundWave.h"

namespace McpSweetenerSteps
{
FName SceneTag(const FString& Prefix) { return FName(*FString::Printf(TEXT("EngineWireSweeteners:%s"), *Prefix)); }

namespace
{
bool AddSound(const FString& Path, double& HeldFrames, McpSweeteners::FSpec& Spec, FString& OutError, FString& OutCode)
{
    McpMusicScore::FStem Sound;
    if (!McpMusicSteps::ReadStem(Path, HeldFrames, Sound, OutError, OutCode))
    {
        return false;
    }
    if (Spec.Sounds.Num() && Sound.SampleRate != Spec.Sounds[0].SampleRate)
    {
        OutError = FString::Printf(TEXT("%s is at %.0f Hz and %s at %.0f Hz: the one-shots share one rate."), *Path, Sound.SampleRate, *Spec.Sounds[0].Path, Spec.Sounds[0].SampleRate);
        return false;
    }
    Spec.Sounds.Add(MoveTemp(Sound));
    return true;
}
} // namespace

bool ReadSpec(const TSharedPtr<FJsonObject>& Payload, bool bSounds, McpSweeteners::FSpec& Spec, FString& OutError, FString& OutCode)
{
    OutCode = TEXT("INVALID_ARGUMENT");
    // Each number is refused outside its range, before it is converted to anything; the list's length before any sound
    // is loaded.
    const TArray<TSharedPtr<FJsonValue>>* Sounds = nullptr;
    if (Payload->HasField(TEXT("sounds")))
    {
        if (!Payload->TryGetArrayField(TEXT("sounds"), Sounds) || !Sounds || Sounds->Num() < 1 || Sounds->Num() > 16) // mcp-cap: input the call is refused; nothing is cut
        {
            OutError = TEXT("sounds names 1 to 16 Sound Waves (asset paths, one sample rate).");
            return false;
        }
        Spec.Sounds.Reset();
        double HeldFrames = 0.0;
        for (const TSharedPtr<FJsonValue>& Value : *Sounds)
        {
            if (!Value.IsValid() || Value->Type != EJson::String || !AddSound(Value->AsString(), HeldFrames, Spec, OutError, OutCode))
            {
                OutError = OutError.IsEmpty() ? FString(TEXT("Each of sounds is a Sound Wave's asset path.")) : OutError;
                return false;
            }
        }
    }
    if (bSounds && Spec.Sounds.Num() == 0)
    {
        OutError = TEXT("sounds (1 to 16 Sound Wave paths of the one-shots) is required.");
        return false;
    }
    const TArray<TSharedPtr<FJsonValue>>* Weights = nullptr;
    if (Payload->HasField(TEXT("weights")))
    {
        bool bValid = Payload->TryGetArrayField(TEXT("weights"), Weights) && Weights && Weights->Num() >= 1 && Weights->Num() <= 16;
        TArray<float> Read;
        float Sum = 0.f;
        for (int32 I = 0; bValid && I < Weights->Num(); ++I)
        {
            double W = 0.0;
            bValid = (*Weights)[I].IsValid() && (*Weights)[I]->Type == EJson::Number && (*Weights)[I]->TryGetNumber(W) && W >= 0.0 && W <= 1e6;
            Read.Add(bValid ? float(W) : 0.f); // converted only once it is in range
            Sum += Read.Last();
        }
        if (!bValid || !(Sum > 0.f))
        {
            OutError = TEXT("weights is 1 to 16 relative weights, each from 0 to 1000000, at least one above 0.");
            return false;
        }
        Spec.Weights = MoveTemp(Read);
    }
    double NoRepeats = Spec.NoRepeats, Subdivision = 1.0, Bpm = 0.0;
    if (!McpSoundscape::ReadNumber(Payload, TEXT("noRepeats"), -1.0, 8.0, true, NoRepeats, OutError) ||
        !McpSoundscape::ReadNumber(Payload, TEXT("ratePerMinute"), 0.0, 600.0, false, Spec.RatePerMinute, OutError) ||
        !McpSoundscape::ReadNumber(Payload, TEXT("tickSeconds"), 0.02, 10.0, false, Spec.PeriodS, OutError) ||
        !McpSoundscape::ReadNumber(Payload, TEXT("subdivision"), 1.0, 8.0, true, Subdivision, OutError) || !McpSoundscape::ReadNumber(Payload, TEXT("bpm"), 30.0, 300.0, false, Bpm, OutError))
    {
        return false;
    }
    Spec.NoRepeats = int32(NoRepeats);
    if (Bpm > 0.0)
    {
        Spec.PeriodS = 60.0 / Bpm / Subdivision;
    }
    // A tick the graph holds (an audit's spec when the request gives none) is a float: it is held to the range at the
    // precision it is stored at, so the 0.02 s a compile accepted reads back inside it.
    if (float(Spec.PeriodS) < 0.02f || float(Spec.PeriodS) > 10.0f || !(Spec.RatePerMinute > 0.0) || Spec.RatePerMinute > 600.0)
    {
        OutError = FString::Printf(TEXT("The tick is 0.02 to 10 s and ratePerMinute above 0 and at most 600 (they are %.6g s and %.6g)."), Spec.PeriodS, Spec.RatePerMinute);
        return false;
    }
    if (Spec.Probability() > 0.5)
    {
        OutError = FString::Printf(TEXT("%.1f events a minute on a %.3f s tick lets %.0f%% of ticks through: use a shorter tick (tickSeconds or a finer subdivision)."), Spec.RatePerMinute,
                                   Spec.PeriodS, 100.0 * Spec.Probability());
        return false;
    }
    return true;
}

bool SoundsFromGraph(const McpSweeteners::FWritten& Written, McpSweeteners::FSpec& Spec, FString& OutError, FString& OutCode)
{
    if (Written.Waves.Num() > 16) // mcp-cap: input the call is refused before any one-shot is loaded
    {
        OutError = FString::Printf(TEXT("The graph picks from %d one-shots; an audit reads at most 16."), Written.Waves.Num());
        OutCode = TEXT("INVALID_ARGUMENT");
        return false;
    }
    double HeldFrames = 0.0;
    for (const FString& Path : Written.Waves)
    {
        if (!AddSound(Path, HeldFrames, Spec, OutError, OutCode))
        {
            return false;
        }
    }
    return Spec.Sounds.Num() > 0;
}

TArray<FEmitter> Emitters(UWorld* World, const FString& Prefix)
{
    TArray<FEmitter> Out;
    const FName Tag = SceneTag(Prefix);
    for (TActorIterator<AAmbientSound> It(World); It; ++It)
    {
        if (!It->Tags.Contains(Tag))
        {
            continue;
        }
        FEmitter Each;
        Each.Actor = *It;
        if (const UAudioComponent* Component = It->GetAudioComponent())
        {
            for (const FAudioParameter& Parameter : Component->DefaultParameters)
            {
                if (Parameter.ParamName == McpSweeteners::SeedInput)
                {
                    Each.Seed = Parameter.IntParam;
                }
            }
        }
        Out.Add(Each);
    }
    return Out;
}

#if MCP_HAS_SWEETENERS
bool BeginProve(UMetaSoundSource& Sound, McpSweeteners::FSpec& Spec, const McpSweeteners::FWritten& Written, const TArray<int32>& Seeds, double AuditSeconds, FProving& Proving,
                TArray<McpMetaSoundRender::FJob>& OutJobs, FString& OutError, FString& OutCode)
{
    // The one-shots the graph read back plays: a seed's render starts once their audio is in memory (McpMetaSoundRender),
    // so a one-shot just imported does not start late on its first tick. Every render plays them, so each must be the
    // caller's to read, as the one-shots an audit given no sounds decodes are (McpMusicSteps::ReadStem).
    TArray<USoundWave*> Played;
    for (const FString& Path : Written.Waves)
    {
        USoundWave* Wave = Path.IsEmpty() ? nullptr : FindObject<USoundWave>(nullptr, *Path);
        const bool bReadable = Wave ? McpCapabilityPrincipal::ActiveRequestPermitsObject(Wave)
                                    : Path.IsEmpty() || McpCapabilityPrincipal::ActiveRequestPermitsPath(FPackageName::ObjectPathToPackageName(Path));
        if (!bReadable)
        {
            OutError = FString::Printf(TEXT("The graph plays %s, which is outside this caller's paths. Nothing was rendered."), *Path);
            OutCode = TEXT("PATH_NOT_PERMITTED");
            return false;
        }
        Played.Add(Wave);
    }
    FProof& Out = Proving.Proof;
    McpSweeteners::CheckGraph(Written, Spec, Out.Graph);
    for (int32 I = 0; I < Spec.Sounds.Num(); ++I)
    {
        // The one-shot as the Wave Player plays it from its start (codec included), by the engine's generator.
        McpMusicScore::FStem& Each = Spec.Sounds[I];
        Each.StartFrame = 0;
        Each.LoopFrames = Each.Frames;
        McpMetaSoundRender::FJob Probe;
        if (!Each.bAsPlayed && !McpMusicGraph::StemProbe(Each, Each.Frames, Probe, OutError))
        {
            return false;
        }
        if (!Each.bAsPlayed)
        {
            OutJobs.Add(MoveTemp(Probe));
            Proving.Probed.Add(I);
        }
    }
    const double SR = Spec.Sounds[0].SampleRate;
    Out.Block = McpMusicGraph::BlockFrames(Sound, SR);
    Proving.Seeds = Seeds;
    if (Proving.Seeds.Num() == 0)
    {
        Proving.Seeds.Add(Written.SeedDefault >= 0 ? Written.SeedDefault : McpSweeteners::Seeds(1, 1)[0]);
    }
    Proving.Frames = FMath::Clamp(FMath::RoundToInt(AuditSeconds * SR), Out.Block, FMath::RoundToInt(600.0 * SR));
    for (int32 I = 0; I < Proving.Seeds.Num() && I < 4; ++I)
    {
        TArray<FAudioParameter> Parameters;
        Parameters.Add(FAudioParameter(McpSweeteners::SeedInput, Proving.Seeds[I]));
        OutJobs.Add_GetRef(McpMusicGraph::Job(Sound, SR, Proving.Frames, TArray<McpMusicCheck::FRequest>(), Parameters)).Waves = Played;
    }
    return true;
}

bool EndProve(McpSweeteners::FSpec& Spec, const McpSweeteners::FWritten& Written, double Hours, FProving& Proving, TArray<McpMetaSoundRender::FRendered>&& Rendered, FString& OutError)
{
    // Every render must hold all the frames asked of it: one cut short is not padded with silence and heard as played.
    const int32 Probes = Proving.Probed.Num();
    for (int32 I = 0; I < Probes + FMath::Min(Proving.Seeds.Num(), 4); ++I)
    {
        const int32 Asked = I < Probes ? Spec.Sounds[Proving.Probed[I]].Frames : Proving.Frames;
        const int32 Made = Rendered.IsValidIndex(I) ? FMath::Min(Rendered[I].Left.Num(), Rendered[I].Right.Num()) : 0;
        if (Made < Asked)
        {
            OutError = FString::Printf(TEXT("The %s render stopped after %d of the %d frames asked."), I < Probes ? *Spec.Sounds[Proving.Probed[I]].Path : TEXT("graph's"), Made, Asked);
            return false;
        }
    }
    FProof& Out = Proving.Proof;
    for (int32 I = 0; I < Probes; ++I)
    {
        McpMusicGraph::TakeAsPlayed(Spec.Sounds[Proving.Probed[I]], MoveTemp(Rendered[I]), Spec.Sounds[Proving.Probed[I]].Frames);
    }
    for (int32 I = 0; I < Proving.Seeds.Num() && I < 4; ++I)
    {
        Out.Heard.Add(McpSweeteners::Hear(Written, Spec, Proving.Seeds[I], Out.Block, Rendered[Probes + I].Left, Rendered[Probes + I].Right));
    }
    Out.Statistics = McpSweeteners::Statistics(Written, Spec, Proving.Seeds, Hours);
    Tally(Out);
    return true;
}

void Tally(FProof& Proof)
{
    Proof.Failed = Proof.Graph.Failed + Proof.Statistics.Failed + Proof.Emitters.Failed;
    for (const McpSweeteners::FHeard& Each : Proof.Heard)
    {
        Proof.Failed += Each.Checked.Failed;
    }
}
#endif

TSharedPtr<FJsonObject> ProofJson(const FProof& Proof)
{
    TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetBoolField(TEXT("pass"), Proof.Failed == 0);
    Out->SetNumberField(TEXT("rulesMissed"), Proof.Failed);
    Out->SetNumberField(TEXT("blockFrames"), Proof.Block);
    Out->SetArrayField(TEXT("graph"), McpMusicSteps::RulesJson(Proof.Graph.Rules));
    TArray<TSharedPtr<FJsonValue>> Heard;
    for (const McpSweeteners::FHeard& Each : Proof.Heard)
    {
        TSharedPtr<FJsonObject> J = MakeShared<FJsonObject>();
        J->SetNumberField(TEXT("events"), Each.Events);
        J->SetNumberField(TEXT("identified"), Each.Identified);
        J->SetNumberField(TEXT("ambiguous"), Each.Ambiguous);
        J->SetNumberField(TEXT("worstOffsetFrames"), Each.WorstOffsetFrames);
        J->SetNumberField(TEXT("worstGainError"), McpMusicSteps::Round(Each.WorstGainError, 1e-6));
        J->SetNumberField(TEXT("residualShare"), McpMusicSteps::Round(Each.ResidualShare, 1e-8));
        J->SetNumberField(TEXT("peakDb"), McpMusicSteps::Round(Each.PeakDb, 0.01));
        J->SetArrayField(TEXT("rules"), McpMusicSteps::RulesJson(Each.Checked.Rules));
        Heard.Add(MakeShared<FJsonValueObject>(J));
    }
    Out->SetArrayField(TEXT("heard"), Heard);
    Out->SetArrayField(TEXT("statistics"), McpMusicSteps::RulesJson(Proof.Statistics.Rules));
    Out->SetArrayField(TEXT("emitters"), McpMusicSteps::RulesJson(Proof.Emitters.Rules));
    return Out;
}
} // namespace McpSweetenerSteps
