// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Acoustics/Outputs/McpAcousticOutputs.h"

#include "Engine/World.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetOutputs.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetSaveRegistry.h"
#include "Misc/PackageName.h"
#include "Safety/McpSafeOperations.h"
#include "Serialization/ObjectReader.h"
#include "Serialization/ObjectWriter.h"
#include "UObject/MetaData.h"
#include "UObject/Package.h"

namespace McpAcousticOutputs
{
namespace
{
const TCHAR* const OwnerKey = TEXT("EngineWire.Acoustics.Owner");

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
} // namespace

FString OwnerOf(const FString& Tag, const UWorld& World) { return FString::Printf(TEXT("%s@%s"), *Tag, *World.GetOutermost()->GetName()); }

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
        OutError = FString::Printf(TEXT("%s is a %s this compile did not make%s; give another prefix or folder. Nothing was changed."), *Existing->GetPathName(),
                                   *Kind->GetName(), Made.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" (%s made it)"), *Made));
        OutCode = TEXT("ASSET_EXISTS");
        return false;
    }
    if (Existing->GetOutermost()->IsDirty())
    {
        OutError = FString::Printf(TEXT("%s has unsaved changes; save or revert it first. Nothing was changed."), *Existing->GetPathName());
        OutCode = TEXT("DIRTY_PACKAGES");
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
        Entry.Asset = Existing;
        Entry.Path = Existing->GetPathName();
        Existing->SetFlags(RF_Transactional);
        return Existing;
    }
    UPackage* Package = McpCreatePackageForNewAsset(PackagePath, OutError, OutCode);
    UObject* Made = Package ? NewObject<UObject>(Package, Kind, FName(*Name), RF_Public | RF_Standalone | RF_Transactional) : nullptr;
    if (!Made)
    {
        Kept.Pop();
        return nullptr;
    }
    MetaOf(*Made).SetValue(Made, OwnerKey, *Owner);
    Entry.Asset = Made;
    Entry.Path = Made->GetPathName();
    Entry.bCreated = true;
    return Made;
}

bool FOutputs::Save(FString& OutError)
{
    for (FKept& Entry : Kept)
    {
        UObject* Asset = Entry.Asset.Get();
        if (!Asset || !SaveLoadedAssetThrottled(Asset, true))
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
        Asset->PostEditChange();
        if (Entry.bSaved && !SaveLoadedAssetThrottled(Asset, true))
        {
            Left.Add(FString::Printf(TEXT("%s is put back in this editor session but could not be saved again: its file keeps this call's write"), *Entry.Path));
            continue;
        }
        Asset->GetOutermost()->SetDirtyFlag(false); // it was clean when taken (Check refuses unsaved changes)
    }
    return Left.Num() > 0 ? FString::Printf(TEXT(" Not every output could be put back: %s."), *FString::Join(Left, TEXT("; ")))
                          : FString(Kept.Num() > 0 ? TEXT(" Every output it wrote was put back as it was.") : TEXT(""));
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
} // namespace McpAcousticOutputs
