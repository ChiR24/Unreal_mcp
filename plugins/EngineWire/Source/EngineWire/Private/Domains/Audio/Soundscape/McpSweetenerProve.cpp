// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Soundscape/McpSweetenerSteps.h"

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
    const TArray<TSharedPtr<FJsonValue>>* Sounds = nullptr;
    if (Payload->TryGetArrayField(TEXT("sounds"), Sounds) && Sounds)
    {
        if (Sounds->Num() > 16)
        {
            OutError = TEXT("sounds names at most 16 Sound Waves.");
            return false;
        }
        Spec.Sounds.Reset();
        double HeldFrames = 0.0;
        for (const TSharedPtr<FJsonValue>& Value : *Sounds)
        {
            if (!AddSound(Value->AsString(), HeldFrames, Spec, OutError, OutCode))
            {
                return false;
            }
        }
    }
    if (bSounds && (Spec.Sounds.Num() == 0 || Spec.Sounds.Num() > 16))
    {
        OutError = TEXT("sounds (1 to 16 Sound Wave paths of the one-shots) is required.");
        return false;
    }
    const TArray<TSharedPtr<FJsonValue>>* Weights = nullptr;
    if (Payload->TryGetArrayField(TEXT("weights"), Weights) && Weights)
    {
        Spec.Weights.Reset();
        for (const TSharedPtr<FJsonValue>& Value : *Weights)
        {
            Spec.Weights.Add(float(FMath::Max(0.0, Value->AsNumber())));
        }
    }
    double Number = 0.0;
    if (Payload->TryGetNumberField(TEXT("noRepeats"), Number))
    {
        Spec.NoRepeats = FMath::Clamp(int32(Number), -1, 8);
    }
    if (Payload->TryGetNumberField(TEXT("ratePerMinute"), Number))
    {
        Spec.RatePerMinute = Number;
    }
    if (Payload->TryGetNumberField(TEXT("tickSeconds"), Number))
    {
        Spec.PeriodS = Number;
    }
    double Bpm = 0.0, Subdivision = 1.0;
    Payload->TryGetNumberField(TEXT("subdivision"), Subdivision);
    if (Payload->TryGetNumberField(TEXT("bpm"), Bpm))
    {
        if (Bpm < 30.0 || Bpm > 300.0 || Subdivision < 1.0 || Subdivision > 8.0)
        {
            OutError = TEXT("bpm is between 30 and 300, subdivision between 1 and 8.");
            return false;
        }
        Spec.PeriodS = 60.0 / Bpm / FMath::RoundToDouble(Subdivision);
    }
    if (Spec.PeriodS < 0.02 || Spec.PeriodS > 10.0 || Spec.RatePerMinute <= 0.0 || Spec.RatePerMinute > 600.0)
    {
        OutError = TEXT("The tick is 0.02 to 10 s and ratePerMinute above 0 and at most 600.");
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
bool BeginProve(UMetaSoundSource& Sound, McpSweeteners::FSpec& Spec, const McpSweeteners::FWritten& Written, const TArray<FEmitter>& Placed, double AuditSeconds, FProving& Proving,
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
    TArray<int32>& Seeds = Proving.Seeds;
    TArray<FString> Strays;
    for (const FEmitter& Each : Placed)
    {
        const UAudioComponent* Component = Each.Actor->GetAudioComponent();
        if (!Component || Component->Sound != &Sound || Each.Seed < 0)
        {
            Strays.Add(Each.Actor->GetActorLabel());
        }
        if (Each.Seed >= 0)
        {
            Seeds.AddUnique(Each.Seed);
        }
    }
    Out.Emitters.Add(TEXT("emitters"), Placed.Num() > 0 && Strays.Num() == 0,
                     Strays.Num() ? FString::Printf(TEXT("%s play another sound or set no Seed"), *FString::Join(Strays, TEXT(", ")))
                                  : FString::Printf(TEXT("%d Ambient Sounds play %s, each with its own Seed"), Placed.Num(), *Sound.GetName()));
    Out.Emitters.Add(TEXT("seeds"), Seeds.Num() == Placed.Num(), FString::Printf(TEXT("%d distinct seeds over %d emitters"), Seeds.Num(), Placed.Num()));
    if (Seeds.Num() == 0)
    {
        Seeds.Add(Written.SeedDefault >= 0 ? Written.SeedDefault : McpSweeteners::Seeds(1, 1)[0]);
    }
    Proving.Frames = FMath::Clamp(FMath::RoundToInt(AuditSeconds * SR), Out.Block, FMath::RoundToInt(600.0 * SR));
    for (int32 I = 0; I < Seeds.Num() && I < 4; ++I)
    {
        TArray<FAudioParameter> Parameters;
        Parameters.Add(FAudioParameter(McpSweeteners::SeedInput, Seeds[I]));
        OutJobs.Add_GetRef(McpMusicGraph::Job(Sound, SR, Proving.Frames, TArray<McpMusicCheck::FRequest>(), Parameters)).Waves = Played;
    }
    return true;
}

void EndProve(McpSweeteners::FSpec& Spec, const McpSweeteners::FWritten& Written, double Hours, FProving& Proving, TArray<McpMetaSoundRender::FRendered>&& Rendered)
{
    FProof& Out = Proving.Proof;
    int32 Next = 0;
    for (const int32 Index : Proving.Probed)
    {
        McpMusicGraph::TakeAsPlayed(Spec.Sounds[Index], MoveTemp(Rendered[Next++]), Spec.Sounds[Index].Frames);
    }
    for (int32 I = 0; I < Proving.Seeds.Num() && I < 4 && Rendered.IsValidIndex(Next); ++I, ++Next)
    {
        Out.Heard.Add(McpSweeteners::Hear(Written, Spec, Proving.Seeds[I], Out.Block, Rendered[Next].Left, Rendered[Next].Right));
    }
    Out.Statistics = McpSweeteners::Statistics(Written, Spec, Proving.Seeds, Hours);
    Out.Failed = Out.Graph.Failed + Out.Statistics.Failed + Out.Emitters.Failed;
    for (const McpSweeteners::FHeard& Each : Out.Heard)
    {
        Out.Failed += Each.Checked.Failed;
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
