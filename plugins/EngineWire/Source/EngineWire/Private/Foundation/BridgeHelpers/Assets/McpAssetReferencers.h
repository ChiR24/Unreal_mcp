#pragma once

#include "CoreMinimal.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/Blueprint.h"
#include "Engine/Level.h"
#include "GameFramework/Actor.h"
#include "ObjectTools.h"
#include "UObject/Package.h"
#include "UObject/ReferencerFinder.h"
#include "Misc/PackageName.h"

// Whether Package is a referencer the delete would break: a content package outside the delete, not the asset's own.
inline bool McpReferencerOutside(const FString& RefPackage, const FString& PackageName, const TArray<FString>& DeleteSet)
{
    const bool bDeletedToo = DeleteSet.ContainsByPredicate([&RefPackage](const FString& D)
        { return RefPackage == D || RefPackage.StartsWith(D + TEXT("/")); });
    return !RefPackage.IsEmpty() && RefPackage != PackageName && !bDeletedToo;
}

// The package a memory referencer breaks: its own, except an actor's, which is its level's map (an actor saved in its own
// external package, /Temp/__ExternalActors__/..., is still placed in and saved with that level).
inline const UPackage* McpReferencerPackage(const UObject* Referencer)
{
    const AActor* Actor = Cast<AActor>(Referencer);
    Actor = Actor ? Actor : (Referencer ? Referencer->GetTypedOuter<AActor>() : nullptr);
    const ULevel* Level = Actor ? Actor->GetLevel() : nullptr;
    return Level ? Level->GetOutermost() : Referencer ? Referencer->GetOutermost() : nullptr;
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
            const UPackage* RefPackage = IsValid(Info.Referencer) ? McpReferencerPackage(Info.Referencer) : nullptr;
            if (!RefPackage || RefPackage == GetTransientPackage() || RefPackage->HasAnyFlags(RF_Transient)) continue;
            const FString RefName = RefPackage->GetName();
            if (RefName.StartsWith(TEXT("/Engine/Transient"))) continue;
            if (McpReferencerOutside(RefName, PackageName, DeleteSet)) Outside.AddUnique(RefName);
        }
    }
    return Outside;
}

// The packages outside DeleteSet that reference each asset under Folder, keyed by that asset's package: a folder delete
// removes them all, and one that stops partway has still broken the users of what it removed. Each asset's registry
// referencers count, and the memory referencers of the loaded ones (an actor placed in the open level from a Blueprint
// in the folder, a material instance made over one of its materials).
inline TMap<FString, TArray<FString>> McpOutsideReferencersOfFolder(const FString& Folder, const TArray<FString>& DeleteSet)
{
    TArray<FAssetData> Assets;
    FAssetRegistryModule::GetRegistry().GetAssetsByPath(FName(*Folder), Assets, /*bRecursive=*/true);
    TMap<FString, TArray<FString>> Outside;
    TArray<UObject*> Loaded;
    for (const FAssetData& Asset : Assets)
    {
        const FString Package = Asset.PackageName.ToString();
        TArray<FAssetIdentifier> Refs;
        FAssetRegistryModule::GetRegistry().GetReferencers(FAssetIdentifier(Asset.PackageName), Refs, UE::AssetRegistry::EDependencyCategory::Package);
        for (const FAssetIdentifier& Ref : Refs)
        {
            const FString RefPackage = Ref.PackageName.ToString();
            if (McpReferencerOutside(RefPackage, Package, DeleteSet)) Outside.FindOrAdd(Package).AddUnique(RefPackage);
        }
        if (UPackage* Found = FindPackage(nullptr, *Package))
        {
            if (UObject* Object = FindObject<UObject>(Found, *FPackageName::GetShortName(Package)); IsValid(Object)) Loaded.Add(Object);
        }
    }
    if (Loaded.Num() == 0) return Outside;
    const auto OutsideName = [&Folder, &DeleteSet](const UObject* Referencer) {
        const UPackage* RefPackage = IsValid(Referencer) ? McpReferencerPackage(Referencer) : nullptr;
        if (!RefPackage || RefPackage == GetTransientPackage() || RefPackage->HasAnyFlags(RF_Transient)) return FString();
        const FString RefName = RefPackage->GetName();
        return !RefName.StartsWith(TEXT("/Engine/Transient")) && McpReferencerOutside(RefName, Folder, DeleteSet) ? RefName : FString();
    };
    const auto AddOutside = [&Outside, &OutsideName](const UObject* Asset, const UObject* Referencer) {
        const FString RefName = OutsideName(Referencer);
        if (!RefName.IsEmpty()) Outside.FindOrAdd(Asset->GetOutermost()->GetName()).AddUnique(RefName);
    };
    // A Blueprint is used through the class it generates: an actor placed from it is an instance of that class, which
    // no property of the actor names, and a variable typed with it references the class, not the Blueprint.
    const auto Referencees = [](UObject* Object) {
        TArray<UObject*> Objects{Object};
        if (const UBlueprint* Blueprint = Cast<UBlueprint>(Object); Blueprint && IsValid(Blueprint->GeneratedClass)) Objects.Add(Blueprint->GeneratedClass);
        return Objects;
    };
    TArray<UObject*> All;
    for (UObject* Object : Loaded)
    {
        All.Append(Referencees(Object));
        const UBlueprint* Blueprint = Cast<UBlueprint>(Object);
        if (!Blueprint || !IsValid(Blueprint->GeneratedClass)) continue;
        TArray<UObject*> Instances;
        GetObjectsOfClass(Blueprint->GeneratedClass, Instances, /*bIncludeDerivedClasses=*/true, RF_ClassDefaultObject | RF_ArchetypeObject);
        for (const UObject* Instance : Instances) AddOutside(Object, Instance);
    }
    // One search over every loaded asset finds whether anything outside uses them in memory; only then is each searched
    // alone, to name the asset it uses.
    const TArray<UObject*> Users = FReferencerFinder::GetAllReferencers(All, nullptr);
    if (!Users.ContainsByPredicate([&OutsideName](const UObject* User) { return !OutsideName(User).IsEmpty(); })) return Outside;
    for (UObject* Object : Loaded)
    {
        for (const UObject* User : FReferencerFinder::GetAllReferencers(Referencees(Object), nullptr)) AddOutside(Object, User);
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
