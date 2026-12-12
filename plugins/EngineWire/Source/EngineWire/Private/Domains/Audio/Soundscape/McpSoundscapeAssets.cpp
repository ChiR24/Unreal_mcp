// Copyright (c) 2025 EngineWire Contributors

// The layers' assets: each layer's attenuation, and its sound class where the sound's own disagrees with whether the
// Audio Volumes apply, owned as every audio compiler's outputs are (McpAudioOutputs). A recompile writes into the assets
// an earlier one left, and that compile's emitters play through them until the new emitters stand: a compile refused
// part way (an asset not made or not saved, an emitter not spawned) gives each of them back its whole state, so the
// earlier soundscape still plays as it did. An output made by hand or by another owner, one with unsaved changes, or
// one that anything but this soundscape's emitters uses (another sound whose class it is, another level's actors), is
// refused before anything is written: putting it back could not restore what was unsaved, and rewriting it would
// change how the other users sound.

#include "Domains/Audio/Soundscape/McpSoundscape.h"

#include "Sound/SoundBase.h"
#include "Sound/SoundClass.h"

namespace McpSoundscape
{
namespace
{
FString AttenuationName(const FLayer& Layer) { return FString::Printf(TEXT("ATT_%s"), *Layer.Name); }

FString ClassName(const FLayer& Layer) { return FString::Printf(TEXT("SC_%s"), *Layer.Name); }
} // namespace

bool FLayerAssets::Check(UWorld& World, const FName& Tag, UClass* Kind, const FString& Folder, const FString& Name, FString& OutError, FString& OutCode) const
{
    if (!Outputs.Check(Folder, Name, Kind, OutError, OutCode))
    {
        return false;
    }
    UObject* Existing = StaticLoadObject(Kind, nullptr, *(Folder / Name + TEXT(".") + Name), nullptr, LOAD_NoWarn | LOAD_Quiet);
    const TArray<FString> Users = Existing ? OtherUsers(World, {Existing}, Tag) : TArray<FString>();
    if (Users.Num() > 0)
    {
        OutError = FString::Printf(TEXT("%s is used by %s, not only by this soundscape's emitters: give another prefix or folder."), *Existing->GetPathName(), *FString::Join(Users, TEXT(", ")));
        OutCode = TEXT("ASSET_EXISTS");
        return false;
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
    // Every output is checked before any is written.
    const FName Tag = SceneTag(Options.Prefix);
    for (int32 L = 0; L < Options.Layers.Num(); ++L)
    {
        if (!Check(World, Tag, USoundAttenuation::StaticClass(), Folder, AttenuationName(Options.Layers[L]), OutError, OutCode) ||
            (NeedsClass[L] && !Check(World, Tag, USoundClass::StaticClass(), Folder, ClassName(Options.Layers[L]), OutError, OutCode)))
        {
            return false;
        }
    }
    for (int32 L = 0; L < Options.Layers.Num(); ++L)
    {
        const FLayer& Layer = Options.Layers[L];
        USoundAttenuation* Attenuation = Outputs.Take<USoundAttenuation>(Folder, AttenuationName(Layer), OutError, OutCode);
        USoundClass* Class = Attenuation && NeedsClass[L] ? Outputs.Take<USoundClass>(Folder, ClassName(Layer), OutError, OutCode) : nullptr;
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
    if (!Outputs.Save(OutError))
    {
        OutError += PutBack() + TEXT(" The level's emitters were not changed.");
        OutCode = TEXT("SAVE_FAILED");
        return false;
    }
    return true;
}

FString FLayerAssets::PutBack()
{
    Attenuations.Reset();
    Classes.Reset();
    return Outputs.Restore();
}
} // namespace McpSoundscape
