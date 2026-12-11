// Copyright (c) 2025 EngineWire Contributors

// The layers' assets: each layer's attenuation, and its sound class where the sound's own disagrees with whether the
// Audio Volumes apply. A recompile writes into the assets an earlier one left, and that compile's emitters play through
// them until the new emitters stand: a compile refused part way (an asset not made or not saved, an emitter not
// spawned) gives each of them back what it held, so the earlier soundscape still plays as it did. An output with unsaved
// changes, or one that anything but this soundscape's emitters uses (another sound whose class it is, another level's
// actors), is refused before anything is written: putting it back could not restore what was unsaved, and rewriting it
// would change how the other users sound.

#include "Domains/Audio/Acoustics/McpAcousticPlace.h"
#include "Domains/Audio/Soundscape/McpSoundscape.h"

#include "Foundation/BridgeHelpers/Assets/McpAssetSaveRegistry.h"
#include "Safety/McpSafeOperations.h"
#include "Sound/SoundBase.h"
#include "Sound/SoundClass.h"

namespace McpSoundscape
{
namespace
{
FString AttenuationName(const FLayer& Layer) { return FString::Printf(TEXT("ATT_%s"), *Layer.Name); }

FString ClassName(const FLayer& Layer) { return FString::Printf(TEXT("SC_%s"), *Layer.Name); }
} // namespace

bool FLayerAssets::Check(UWorld& World, const FName& Tag, UClass* Kind, const FString& Path, FString& OutError, FString& OutCode)
{
    UObject* Existing = nullptr;
    if (!McpCheckOwnOutputPath(Path, Kind, nullptr, Existing, OutError, OutCode))
    {
        return false;
    }
    if (Existing && Existing->GetOutermost()->IsDirty())
    {
        OutError = FString::Printf(TEXT("%s has unsaved changes: save or revert it first (a refused compile could not give them back)."), *Path);
        OutCode = TEXT("UNSAVED_CHANGES");
        return false;
    }
    const TArray<FString> Users = Existing ? OtherUsers(World, {Existing}, Tag) : TArray<FString>();
    if (Users.Num() > 0)
    {
        OutError = FString::Printf(TEXT("%s is used by %s, not only by this soundscape's emitters: give another prefix or folder."), *Path, *FString::Join(Users, TEXT(", ")));
        OutCode = TEXT("ASSET_EXISTS");
        return false;
    }
    FKept& Each = Kept.AddDefaulted_GetRef();
    Each.bExisted = Existing != nullptr;
    if (const USoundAttenuation* Attenuation = Cast<USoundAttenuation>(Existing))
    {
        Each.Attenuation = Attenuation->Attenuation;
    }
    if (const USoundClass* Class = Cast<USoundClass>(Existing))
    {
        Each.bAmbientVolumes = Class->Properties.bApplyAmbientVolumes;
        Each.Parent = Class->ParentClass;
    }
    return true;
}

bool FLayerAssets::Write(UWorld& World, const FOptions& Options, const FString& Folder, TArray<TSharedPtr<FJsonValue>>& OutAssets, FString& OutError, FString& OutCode)
{
    // A sound class only where the sound's own disagrees with whether the Audio Volumes should apply (the class decides
    // it, FActiveSound); decided once, before a class this call writes could be a layer sound's own.
    TArray<bool> NeedsClass;
    for (const FLayer& Layer : Options.Layers)
    {
        NeedsClass.Add(Layer.Sound->ShouldApplyInteriorVolumes() != Layer.bAmbientZones);
    }
    // Every output is checked, and what it holds kept, before any is written.
    const FName Tag = SceneTag(Options.Prefix);
    for (int32 L = 0; L < Options.Layers.Num(); ++L)
    {
        if (!Check(World, Tag, USoundAttenuation::StaticClass(), Folder / AttenuationName(Options.Layers[L]), OutError, OutCode) ||
            (NeedsClass[L] && !Check(World, Tag, USoundClass::StaticClass(), Folder / ClassName(Options.Layers[L]), OutError, OutCode)))
        {
            Kept.Reset();
            return false;
        }
    }
    int32 At = 0;
    for (int32 L = 0; L < Options.Layers.Num(); ++L)
    {
        const FLayer& Layer = Options.Layers[L];
        USoundAttenuation* Attenuation = McpAcousticPlace::FindOrCreate<USoundAttenuation>(Folder, AttenuationName(Layer), OutError, OutCode);
        Kept[At++].Asset = Attenuation;
        USoundClass* Class = Attenuation && NeedsClass[L] ? McpAcousticPlace::FindOrCreate<USoundClass>(Folder, ClassName(Layer), OutError, OutCode) : nullptr;
        if (Attenuation && NeedsClass[L])
        {
            Kept[At++].Asset = Class;
        }
        if (!Attenuation || (NeedsClass[L] && !Class))
        {
            OutError += PutBack() + TEXT(" Nothing was saved, and the level's emitters were not changed.");
            OutCode = OutCode.IsEmpty() ? FString(TEXT("CREATE_FAILED")) : OutCode;
            return false;
        }
        Attenuation->Attenuation = McpSoundscape::Attenuation(Layer);
        Attenuation->MarkPackageDirty();
        OutAssets.Add(MakeShared<FJsonValueString>(Attenuation->GetPathName()));
        if (Class)
        {
            Class->Properties.bApplyAmbientVolumes = Layer.bAmbientZones;
            USoundClass* Parent = Layer.Sound->GetSoundClass();
            Class->ParentClass = Parent != Class ? Parent : nullptr;
            Class->MarkPackageDirty();
            OutAssets.Add(MakeShared<FJsonValueString>(Class->GetPathName()));
        }
        Attenuations.Add(Attenuation);
        Classes.Add(Class);
    }
    for (FKept& Each : Kept)
    {
        if (!SaveLoadedAssetThrottled(Each.Asset, true))
        {
            OutError = FString::Printf(TEXT("%s could not be saved to disk."), *Each.Asset->GetPathName()) + PutBack() + TEXT(" The level's emitters were not changed.");
            OutCode = TEXT("SAVE_FAILED");
            return false;
        }
        Each.bSaved = true;
    }
    return true;
}

TArray<UObject*> FLayerAssets::Saved() const
{
    TArray<UObject*> Out;
    for (const FKept& Each : Kept)
    {
        if (Each.bSaved)
        {
            Out.Add(Each.Asset);
        }
    }
    return Out;
}

FString FLayerAssets::PutBack()
{
    TArray<FString> Left;
    for (int32 I = Kept.Num() - 1; I >= 0; --I)
    {
        const FKept& Each = Kept[I];
        if (!Each.Asset)
        {
            continue;
        }
        const FString Path = Each.Asset->GetPathName();
        if (!Each.bExisted)
        {
            if (!McpSafeOperations::McpDeleteAssetAndFile(Path))
            {
                Left.Add(FString::Printf(TEXT("%s, made by this call, could not be deleted"), *Path));
            }
            continue;
        }
        if (USoundAttenuation* Attenuation = Cast<USoundAttenuation>(Each.Asset))
        {
            Attenuation->Attenuation = Each.Attenuation;
        }
        if (USoundClass* Class = Cast<USoundClass>(Each.Asset))
        {
            Class->Properties.bApplyAmbientVolumes = Each.bAmbientVolumes;
            Class->ParentClass = Each.Parent;
        }
        if (Each.bSaved && !SaveLoadedAssetThrottled(Each.Asset, true))
        {
            Left.Add(FString::Printf(TEXT("%s holds what it held again, but its file keeps this call's values: it could not be saved back"), *Path));
        }
        else if (!Each.bSaved) // it was saved when this call began (Check)
        {
            Each.Asset->GetOutermost()->SetDirtyFlag(false);
        }
    }
    Kept.Reset();
    Attenuations.Reset();
    Classes.Reset();
    return Left.Num() ? FString::Printf(TEXT(" The layers' assets were put back, except: %s."), *FString::Join(Left, TEXT("; ")))
                      : FString(TEXT(" Every layer asset an earlier compile left holds what it held before this call, and none it made is left."));
}
} // namespace McpSoundscape
