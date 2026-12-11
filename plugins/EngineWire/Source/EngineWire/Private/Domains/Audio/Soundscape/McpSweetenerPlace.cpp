// Copyright (c) 2025 EngineWire Contributors

// compile_sweeteners' last step, once its proof has rendered on a probe (McpSweetenerLatent.cpp): the graph written
// into the asset, the new emitters placed, the asset saved, and only then the emitters an earlier compile placed
// removed, all in one undo step. A step that stops part way destroys what it placed and takes its write back, so a
// refused compile leaves the asset, its file and the level's emitters as they were. What was placed is then checked as
// an audit checks it.

#include "Domains/Audio/Soundscape/McpSweetenerSteps.h"

#if MCP_HAS_SWEETENERS
#include "Domains/Audio/McpAudioPrivate.h"
#include "Domains/Audio/Acoustics/McpAcousticPlace.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetSaveRegistry.h"
#include "Foundation/McpScopedEditorTransaction.h"

namespace McpSweetenerSteps
{
namespace
{
// The emitters at Plan's spots, each setting its own Seed and added to Replacement as it is placed; false with OutError
// when one cannot be spawned.
bool Place(UWorld& World, UMetaSoundSource& Sound, const FPlan& Plan, McpAcousticPlace::FReplacement& Replacement, TArray<TSharedPtr<FJsonValue>>& OutPlaced, FString& OutError)
{
    for (int32 I = 0; I < Plan.At.Num(); ++I)
    {
        FActorSpawnParameters Spawn;
        Spawn.ObjectFlags = RF_Transactional;
        AAmbientSound* Actor = World.SpawnActor<AAmbientSound>(AAmbientSound::StaticClass(), Plan.At[I], FRotator::ZeroRotator, Spawn);
        UAudioComponent* Component = Actor ? Actor->GetAudioComponent() : nullptr;
        if (!Component)
        {
            OutError = FString::Printf(TEXT("Sweetener emitter %d of %d could not be spawned."), I + 1, Plan.At.Num());
            return false;
        }
        Replacement.Add(Actor);
        Actor->SetActorLabel(FString::Printf(TEXT("%s_%02d"), *Plan.Prefix, I + 1));
        Actor->Tags.Add(SceneTag(Plan.Prefix));
        Component->SetSound(&Sound);
        Component->bOverrideAttenuation = true;
        Component->AttenuationOverrides.bAttenuate = true;
        Component->AttenuationOverrides.bSpatialize = true;
        Component->AttenuationOverrides.AttenuationShape = EAttenuationShape::Sphere;
        Component->AttenuationOverrides.AttenuationShapeExtents = FVector(FMath::Max(0.0, Plan.Radius), 0.0, 0.0);
        Component->AttenuationOverrides.FalloffDistance = float(FMath::Max(1.0, Plan.Falloff));
        Component->VolumeMultiplier = float(FMath::Clamp(Plan.Volume, 0.0, 4.0));
        Component->DefaultParameters.Add(FAudioParameter(McpSweeteners::SeedInput, Plan.Seeds[I]));
        Component->bAutoActivate = true;
        TSharedPtr<FJsonObject> J = MakeShared<FJsonObject>();
        J->SetStringField(TEXT("actor"), Actor->GetActorLabel());
        J->SetNumberField(TEXT("seed"), Plan.Seeds[I]);
        J->SetNumberField(TEXT("x"), FMath::RoundToDouble(Plan.At[I].X));
        J->SetNumberField(TEXT("y"), FMath::RoundToDouble(Plan.At[I].Y));
        J->SetNumberField(TEXT("z"), FMath::RoundToDouble(Plan.At[I].Z));
        OutPlaced.Add(MakeShared<FJsonValueObject>(J));
    }
    return true;
}
} // namespace

TArray<int32> CheckEmitters(const UMetaSoundSource& Sound, const TArray<FEmitter>& Placed, FProof& Proof, const TArray<int32>* Proved)
{
    TArray<int32> Seeds;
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
    Proof.Emitters = McpMusicCheck::FChecked();
    Proof.Emitters.Add(TEXT("emitters"), Placed.Num() > 0 && Strays.Num() == 0,
                       Strays.Num() ? FString::Printf(TEXT("%s play another sound or set no Seed"), *FString::Join(Strays, TEXT(", ")))
                                    : FString::Printf(TEXT("%d Ambient Sounds play %s, each with its own Seed"), Placed.Num(), *Sound.GetName()));
    // A compile proves the seeds it then places: the emitters must set exactly those.
    const bool bProved = !Proved || (Proved->Num() == Seeds.Num() && !Seeds.ContainsByPredicate([Proved](int32 Seed) { return !Proved->Contains(Seed); }));
    Proof.Emitters.Add(TEXT("seeds"), Seeds.Num() == Placed.Num() && bProved,
                       FString::Printf(TEXT("%d distinct seeds over %d emitters%s"), Seeds.Num(), Placed.Num(), bProved ? TEXT("") : TEXT(", not the seeds the proof rendered")));
    return Seeds;
}

UMetaSoundSource* WriteAndPlace(UWorld& World, const FPlan& Plan, const McpSweeteners::FSpec& Spec, FProof& Proof, const TSharedPtr<FJsonObject>& Resp, FString& OutError,
                                FString& OutCode)
{
    // The emitters a rerun replaces must still be the caller's to remove: the level may have changed while the proof rendered.
    TArray<AActor*> Old;
    if (!McpAcousticPlace::OwnTagged(&World, AAmbientSound::StaticClass(), SceneTag(Plan.Prefix), Old, OutError))
    {
        OutCode = TEXT("PATH_NOT_PERMITTED");
        return nullptr;
    }
    const FString Name = FPackageName::GetShortName(Plan.AssetPath);
    FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Compile Sweeteners")), EMcpMutationDurability::EditorStateOnly, TArray<UObject*>());
    const bool bExisted = LoadObject<UMetaSoundSource>(nullptr, *(Plan.AssetPath + TEXT(".") + Name), nullptr, LOAD_NoWarn | LOAD_Quiet) != nullptr;
    UMetaSoundSource* Sound = McpAcousticPlace::FindOrCreate<UMetaSoundSource>(FPackageName::GetLongPackagePath(Plan.AssetPath), Name, OutError, OutCode);
    if (!Sound)
    {
        OutCode = OutCode.IsEmpty() ? FString(TEXT("CREATE_FAILED")) : OutCode;
        OutError += TEXT(" The level's emitters were not changed.");
        return nullptr;
    }
    if (!bExisted)
    {
        TScriptInterface<IMetaSoundDocumentInterface> Document(Sound);
        FMetaSoundFrontendDocumentBuilder Builder(Document);
        Builder.InitDocument();
        FAssetRegistryModule::AssetCreated(Sound);
    }
    // What the probe rendered describes the asset only at the probe's rates: settings changed meanwhile refuse the write.
    const McpMetaSoundRender::FRates Now = McpMetaSoundRender::RatesOf(*Sound, Spec.Sounds[0].SampleRate);
    McpSweeteners::FWritten Written;
    bool bDone = false;
    if (Now != Plan.Rates)
    {
        OutError = FString::Printf(TEXT("%s now renders at %d Hz in %d-frame blocks, not at the %d Hz in %d-frame blocks the proof rendered at: its settings changed while it rendered. Compile it again."),
                                   *Sound->GetPathName(), Now.SampleRate, Now.BlockFrames, Plan.Rates.SampleRate, Plan.Rates.BlockFrames);
        OutCode = TEXT("RENDER_FAILED");
    }
    else if (!McpSweeteners::Write(*Sound, Spec, Plan.SeedDefault, OutError) || !McpSweeteners::ReadBack(*Sound, Written, OutError))
    {
        OutCode = TEXT("WRITE_FAILED");
    }
    else
    {
        // The new emitters stand before the asset is saved, and the old ones go only once it is: a spawn or a save that
        // fails destroys the new ones (FReplacement) before the write is taken back, and the old ones play on as they did.
        McpAcousticPlace::FReplacement Replacement(&World, Old);
        TArray<TSharedPtr<FJsonValue>> Placed;
        if (!Place(World, *Sound, Plan, Replacement, Placed, OutError))
        {
            OutCode = TEXT("SPAWN_FAILED");
        }
        else if (!SaveLoadedAssetThrottled(Sound, true))
        {
            OutError = FString::Printf(TEXT("%s could not be saved to disk."), *Sound->GetPathName());
            OutCode = TEXT("SAVE_FAILED");
        }
        else
        {
            Resp->SetNumberField(TEXT("removed"), Replacement.Commit());
            Resp->SetArrayField(TEXT("emitters"), Placed);
            bDone = true;
        }
    }
    if (!bDone)
    {
        OutError += McpAcousticPlace::TakeBack(Transaction, *Sound, !bExisted) + TEXT(" The level's emitters were not changed.");
        return nullptr;
    }
    Transaction.DescribeInto(Resp);
    // The proof describes what was saved and placed: the graph read back from the asset, the emitters as they stand.
    Proof.Graph = McpMusicCheck::FChecked();
    McpSweeteners::CheckGraph(Written, Spec, Proof.Graph);
    CheckEmitters(*Sound, Emitters(&World, Plan.Prefix), Proof, &Plan.Seeds);
    Tally(Proof);
    return Sound;
}
} // namespace McpSweetenerSteps
#endif
