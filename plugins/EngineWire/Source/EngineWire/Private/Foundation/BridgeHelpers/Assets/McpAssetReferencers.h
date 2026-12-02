#pragma once

#include "CoreMinimal.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "ObjectTools.h"
#include "UObject/Package.h"
#include "Misc/PackageName.h"

// Whether Package is a referencer the delete would break: a content package outside the delete, not the asset's own.
inline bool McpReferencerOutside(const FString& RefPackage, const FString& PackageName, const TArray<FString>& DeleteSet)
{
    const bool bDeletedToo = DeleteSet.ContainsByPredicate([&RefPackage](const FString& D)
        { return RefPackage == D || RefPackage.StartsWith(D + TEXT("/")); });
    return !RefPackage.IsEmpty() && RefPackage != PackageName && !bDeletedToo;
}

// The packages that reference PackageName and are not themselves being deleted: DeleteSet holds the
// package names of the delete, and a folder in it covers everything under it. Deleting an asset these
// still use breaks them, so delete keeps it (unless force) and bulk_delete keeps it.
// The registry knows a referencer only from its file as last scanned; an asset made or changed in this session (a
// material instance made over the asset a moment ago) references it in memory first, so the loaded asset's memory
// referencers are gathered too, the way the editor's own delete finds them.
inline TArray<FString> McpOutsideReferencers(const FString& PackageName, const TArray<FString>& DeleteSet)
{
    TArray<FAssetIdentifier> Refs;
    FAssetRegistryModule::GetRegistry().GetReferencers(FAssetIdentifier(FName(*PackageName)), Refs,
                                                       UE::AssetRegistry::EDependencyCategory::Package);
    TArray<FString> Outside;
    for (const FAssetIdentifier& Ref : Refs)
    {
        const FString RefPackage = Ref.PackageName.ToString();
        if (McpReferencerOutside(RefPackage, PackageName, DeleteSet)) Outside.AddUnique(RefPackage);
    }
    // Only when loaded: an asset not in memory has no memory referencers (loading one would have loaded it).
    UPackage* Package = FindPackage(nullptr, *PackageName);
    if (UObject* Asset = Package ? FindObject<UObject>(Package, *FPackageName::GetShortName(PackageName)) : nullptr)
    {
        if (!IsValid(Asset) || !Asset->IsAsset()) return Outside;
        bool bReferenced = false, bReferencedByUndo = false;
        FReferencerInformationList Memory;
        ObjectTools::GatherObjectReferencersForDeletion(Asset, bReferenced, bReferencedByUndo, &Memory);
        for (const FReferencerInformation& Info : Memory.ExternalReferences)
        {
            // A referencer already deleted and waiting for garbage collection breaks nothing.
            const UPackage* RefPackage = IsValid(Info.Referencer) ? Info.Referencer->GetOutermost() : nullptr;
            if (!RefPackage || RefPackage == GetTransientPackage() || RefPackage->HasAnyFlags(RF_Transient)) continue;
            const FString RefName = RefPackage->GetName();
            if (RefName.StartsWith(TEXT("/Temp/")) || RefName.StartsWith(TEXT("/Engine/Transient"))) continue;
            if (McpReferencerOutside(RefName, PackageName, DeleteSet)) Outside.AddUnique(RefName);
        }
    }
    return Outside;
}

// Takes out of DeleteSet every package something outside it still references, handing each to Kept(Index, Users)
// first. Until nothing changes: an asset used only by one this keeps is outside-referenced in turn, and one pass
// deleted it and left the kept asset pointing at nothing.
template <typename TKept>
void McpKeepOutsideReferenced(TArray<FString>& DeleteSet, TKept&& Kept)
{
    for (bool bKeptOne = true; bKeptOne;)
    {
        bKeptOne = false;
        for (int32 Index = DeleteSet.Num() - 1; Index >= 0; --Index)
        {
            TArray<FString> Users = McpOutsideReferencers(DeleteSet[Index], DeleteSet);
            if (Users.Num() > 0)
            {
                Kept(Index, MoveTemp(Users));
                DeleteSet.RemoveAt(Index);
                bKeptOne = true;
            }
        }
    }
}
