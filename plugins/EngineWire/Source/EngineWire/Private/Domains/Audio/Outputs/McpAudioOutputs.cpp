// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Outputs/McpAudioOutputs.h"

#include "Domains/AssetWorkflow/GraphIr/McpGraphIrMetaSound.h"
#include "Editor.h"
#include "Engine/World.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetOutputs.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetSaveRegistry.h"
#include "Misc/App.h"
#include "Misc/PackageName.h"
#include "Safety/McpSafeOperations.h"
#include "Serialization/ObjectReader.h"
#include "Serialization/ObjectWriter.h"
#include "UObject/MetaData.h"
#include "UObject/Package.h"
#if MCP_HAS_GRAPH_IR_METASOUND
#include "Domains/Audio/McpMetaSoundWriter.h"
#endif

namespace McpAudioOutputs
{
namespace
{
const TCHAR* const OwnerKey = TEXT("EngineWire.Audio.Owner");

// The package metadata as one reference: an FMetaData from 5.6, a UMetaData object before.
#if MCP_HAS_PACKAGE_METADATA_STRUCT
FMetaData& MetaOf(const UObject& Asset)
{
    return Asset.GetOutermost()->GetMetaData();
}
#else
UMetaData& MetaOf(const UObject& Asset)
{
    return *Asset.GetOutermost()->GetMetaData();
}
#endif

// The object's own package metadata (its owner, a score's timing): kept and put back with its state, which an
// FObjectWriter does not hold.
TMap<FName, FString> MetaValues(const UObject& Asset)
{
    const TMap<FName, FString>* Values = MetaOf(Asset).GetMapForObject(&Asset);
    return Values ? *Values : TMap<FName, FString>();
}

// An output put back from its kept state, as an undo puts an object back (PostEditUndo: a MetaSound's builder reloads
// its document); a MetaSound's graph registered again, as the MetaSound editor does, so it plays what it holds.
void PutBackAsUndone(UObject& Asset)
{
    Asset.PostEditUndo();
#if MCP_HAS_GRAPH_IR_METASOUND && __has_include("MetasoundEditorSubsystem.h")
    UMetaSoundSource* Sound = Cast<UMetaSoundSource>(&Asset);
    UMetaSoundEditorSubsystem* Editor = GEditor ? GEditor->GetEditorSubsystem<UMetaSoundEditorSubsystem>() : nullptr;
    if (Sound && Editor)
    {
        Sound->ConformObjectToDocument();
        Editor->RegisterGraphWithFrontend(*Sound);
    }
#endif
}
// The editor run an unsaved map's outputs belong to, after its package in their owner.
FString ThisRun() { return FApp::GetInstanceId().ToString(EGuidFormats::Digits); }

// Who made an output another owner holds, for a refusal: its owner when the caller may see where it was made (the map or
// source after its tag), else only that another compile made it.
FString MakerText(const FString& Made)
{
    FString Tag, Where, Path, Run;
    if (Made.IsEmpty())
    {
        return FString();
    }
    // A package name holds neither @ nor #: the last @ starts where it was made, and a # the run of an unsaved map.
    if (!Made.Split(TEXT("@"), &Tag, &Where, ESearchCase::CaseSensitive, ESearchDir::FromEnd))
    {
        return FString::Printf(TEXT(" (%s made it)"), *Made);
    }
    if (!Where.Split(TEXT("#"), &Path, &Run))
    {
        Path = Where;
    }
    if (!McpCapabilityPrincipal::ActiveRequestPermitsPath(Path))
    {
        return FString(TEXT(" (another compile made it)"));
    }
    return Run.IsEmpty() || Run == ThisRun() ? FString::Printf(TEXT(" (%s@%s made it)"), *Tag, *Path)
                                             : FString::Printf(TEXT(" (%s@%s, a map not saved in an earlier editor run, made it)"), *Tag, *Path);
}
} // namespace

FString OwnerOf(const FString& Tag, const UObject& Source)
{
    const FString Package = Source.GetOutermost()->GetName();
    return FPackageName::IsTempPackage(Package) ? FString::Printf(TEXT("%s@%s#%s"), *Tag, *Package, *ThisRun()) : FString::Printf(TEXT("%s@%s"), *Tag, *Package);
}

FString FolderFor(const TSharedPtr<FJsonObject>& Payload, const FString& Base, const UWorld& World)
{
    FString Folder;
    if (Payload.IsValid() && Payload->TryGetStringField(TEXT("folder"), Folder) && !Folder.IsEmpty())
    {
        return Folder;
    }
    return Base / FPackageName::GetShortName(World.GetOutermost()->GetName());
}

FOutputs::~FOutputs()
{
    if (!bKept)
    {
        Restore();
    }
}

bool FOutputs::Check(const FString& Folder, const FString& Name, UClass* Kind, FString& OutError, FString& OutCode) const
{
    UObject* Existing = nullptr;
    if (!McpCheckOwnOutputPath(Folder / Name, Kind, nullptr, Existing, OutError, OutCode))
    {
        return false;
    }
    if (!Existing)
    {
        return true;
    }
    const FString Made = MetaOf(*Existing).GetValue(Existing, OwnerKey);
    if (Made != Owner)
    {
        OutError = FString::Printf(TEXT("%s is a %s this compile did not make%s; give it another path (prefix, folder or assetPath). Nothing was changed."), *Existing->GetPathName(),
                                   *Kind->GetName(), *MakerText(Made));
        OutCode = TEXT("ASSET_EXISTS");
        return false;
    }
    if (Existing->GetOutermost()->IsDirty())
    {
        OutError = FString::Printf(TEXT("%s has unsaved changes; save or revert it first (a refused compile could not give them back). Nothing was changed."),
                                   *Existing->GetPathName());
        OutCode = TEXT("UNSAVED_CHANGES");
        return false;
    }
    return true;
}

UObject* FOutputs::Take(const FString& Folder, const FString& Name, UClass* Kind, FString& OutError, FString& OutCode)
{
    if (!Check(Folder, Name, Kind, OutError, OutCode))
    {
        return nullptr;
    }
    const FString PackagePath = Folder / Name;
    UObject* Existing = nullptr;
    McpCheckOwnOutputPath(PackagePath, Kind, nullptr, Existing, OutError, OutCode);
    FKept& Entry = Kept.AddDefaulted_GetRef();
    if (Existing)
    {
        // Its whole state, not a delta against its defaults, so reading it back restores every property.
        FObjectWriter Writer(Existing, Entry.Before, false, false, false);
        Entry.Meta = MetaValues(*Existing);
        Entry.Asset = Existing;
        Entry.Path = Existing->GetPathName();
        Existing->SetFlags(RF_Transactional);
        Existing->Modify(); // an open step records it too; Restore does not depend on it
        return Existing;
    }
    UPackage* Package = McpCreatePackageForNewAsset(PackagePath, OutError, OutCode);
    const TGuardValue<ITransaction*> NoStep(GUndo, nullptr); // no part of an open step (Write)
    UObject* Made = Package ? NewObject<UObject>(Package, Kind, FName(*Name), RF_Public | RF_Standalone | RF_Transactional) : nullptr;
    if (!Made)
    {
        if (Package)
        {
            OutError = FString::Printf(TEXT("The %s %s could not be created."), *Kind->GetName(), *PackagePath);
            OutCode = TEXT("CREATE_FAILED");
        }
        Kept.Pop();
        return nullptr;
    }
    MetaOf(*Made).SetValue(Made, OwnerKey, *Owner);
    Entry.Asset = Made;
    Entry.Path = Made->GetPathName();
    Entry.bCreated = true;
    return Made;
}

bool FOutputs::Created(const UObject& Asset) const
{
    return Kept.ContainsByPredicate([&Asset](const FKept& Entry) { return Entry.bCreated && Entry.Asset.Get() == &Asset; });
}

bool FOutputs::Write(const UObject& Asset, TFunctionRef<bool()> Work) const
{
    const TGuardValue<ITransaction*> Step(GUndo, Created(Asset) ? nullptr : GUndo);
    return Work();
}

bool FOutputs::Save(FString& OutError)
{
    for (FKept& Entry : Kept)
    {
        UObject* Asset = Entry.Asset.Get();
        if (!Asset || !Write(*Asset, [Asset]() { return SaveLoadedAssetThrottled(Asset, true); }))
        {
            OutError = FString::Printf(TEXT("%s could not be saved to disk."), *Entry.Path);
            return false;
        }
        Entry.bSaved = true;
    }
    return true;
}

FString FOutputs::Restore()
{
    if (bRestored || bKept)
    {
        return FString();
    }
    bRestored = true;
    TArray<FString> Left;
    for (int32 I = Kept.Num() - 1; I >= 0; --I)
    {
        const FKept& Entry = Kept[I];
        UObject* Asset = Entry.Asset.Get();
        if (Entry.bCreated)
        {
            if (Asset && !McpSafeOperations::McpDeleteAssetAndFile(Entry.Path))
            {
                Left.Add(FString::Printf(TEXT("%s, made by this call, stays%s"), *Entry.Path, Entry.bSaved ? TEXT(" on disk") : TEXT(" in this editor session, unsaved")));
            }
            continue;
        }
        if (!Asset)
        {
            Left.Add(FString::Printf(TEXT("%s could not be put back%s"), *Entry.Path, Entry.bSaved ? TEXT(": its file keeps this call's write") : TEXT("")));
            continue;
        }
        FObjectReader Reader(Asset, Entry.Before, false, false);
        MetaOf(*Asset).SetObjectValues(Asset, Entry.Meta);
        PutBackAsUndone(*Asset);
        if (Entry.bSaved && !SaveLoadedAssetThrottled(Asset, true))
        {
            Left.Add(FString::Printf(TEXT("%s is put back in this editor session but could not be saved again: its file keeps this call's write"), *Entry.Path));
            continue;
        }
        Asset->GetOutermost()->SetDirtyFlag(false); // it was clean when taken (Check refuses unsaved changes)
    }
    return Left.Num() > 0 ? FString::Printf(TEXT(" Not every output could be put back: %s."), *FString::Join(Left, TEXT("; ")))
                          : FString(Kept.Num() > 0 ? TEXT(" Every output it wrote is as it was before the call, and none it made is left.") : TEXT(""));
}

TArray<UObject*> FOutputs::Assets() const
{
    TArray<UObject*> Out;
    for (const FKept& Entry : Kept)
    {
        if (UObject* Asset = Entry.Asset.Get())
        {
            Out.Add(Asset);
        }
    }
    return Out;
}
} // namespace McpAudioOutputs
