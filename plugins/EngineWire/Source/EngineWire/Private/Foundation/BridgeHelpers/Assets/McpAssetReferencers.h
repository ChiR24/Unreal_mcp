#pragma once

#include "CoreMinimal.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Core/Security/McpReplyJudge.h"
#include "EditorAssetLibrary.h"
#include "Engine/Blueprint.h"
#include "Engine/Level.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/Solvers/McpStrongComponents.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "ObjectTools.h"
#include "UObject/Package.h"
#include "UObject/ReferencerFinder.h"
#include "Misc/PackageName.h"

// The package a delete would break through this referencer, a content package outside the delete and not the asset's own;
// empty when it breaks none. An actor or object kept in a file of its own beside a level (/Game/__ExternalActors__/<map>/...)
// goes with that level and is named as it: a level of 600 actors read as 600 users of itself, and its folder was kept.
inline FString McpReferencerOutside(const FString& RefPackage, const FString& PackageName, const TArray<FString>& DeleteSet)
{
    const FString Level = McpReplyJudge::AnswersTo(RefPackage);
    const auto Covers = [&RefPackage, &Level](const FString& D)
    {
        return RefPackage == D || Level == D || RefPackage.StartsWith(D + TEXT("/")) || Level.StartsWith(D + TEXT("/"));
    };
    return RefPackage == PackageName || Level == PackageName || DeleteSet.ContainsByPredicate(Covers) ? FString() : Level;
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

// Whether a referencer a delete would break lies outside the active caller's paths: an actor's own file beside a level by
// that level's map, as the reply judge reads it. Never for a caller held to no paths.
ENGINEWIRE_API bool McpReferencerOutsideCaller(const FString& RefPackage);

// Users as the active caller may be told of them: a caller held to paths keeps its own by name, and gets one
// McpReplyScope::Placeholder in place of every one outside its paths, so a refusal says that content there still uses
// the asset without naming or counting it. A caller held to no paths keeps every name.
ENGINEWIRE_API void McpTellUsers(TArray<FString>& Users);

// Whether told users (McpTellUsers) hold content outside the caller's paths. A caller held to paths may not change that
// content, so it never deletes what that content uses, force or not: the delete would break it.
ENGINEWIRE_API bool McpUsedOutsideCaller(const TArray<FString>& Users);

// What a refusal tells a caller held to paths when content outside them uses what it would delete.
inline constexpr const TCHAR* McpUsedOutsideCallerNote = TEXT("An asset that content outside the paths this caller may use "
    "still uses is never deleted by this caller, force or not: the delete would break that content.");

// Who uses Asset in memory. A delete that meets an object the loader still holds sends the engine back to its old search for the rest
// of the session ("Detected inconsistencies between reference gathering algorithms"): slow, and blind to a level whose placed copies
// name a Blueprint by its class alone. Every search here goes the new way, unless somebody chose the old one at the console.
inline void McpGatherReferencers(UObject* Asset, bool& bOutReferenced, bool& bOutByUndo, FReferencerInformationList& OutUsers)
{
    IConsoleVariable* const OldWay = IConsoleManager::Get().FindConsoleVariable(TEXT("Editor.UseLegacyGetReferencersForDeletion"));
    if (OldWay && OldWay->GetBool() && (OldWay->GetFlags() & ECVF_SetByMask) == ECVF_SetByCode) OldWay->Set(0, ECVF_SetByCode);
    ObjectTools::GatherObjectReferencersForDeletion(Asset, bOutReferenced, bOutByUndo, &OutUsers);
}

// The packages that reference PackageName and are not themselves being deleted, as the caller may be told of them
// (McpTellUsers): DeleteSet holds the package names of the delete, and a folder in it covers everything under it.
// Deleting an asset these still use breaks them, so delete keeps it (unless force, and always when McpUsedOutsideCaller)
// and bulk_delete keeps it.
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
        const FString User = McpReferencerOutside(Ref.PackageName.ToString(), PackageName, DeleteSet);
        if (!User.IsEmpty()) Outside.AddUnique(User);
    }
    // Only when loaded: an asset not in memory has no memory referencers (loading one would have loaded it).
    UPackage* Package = FindPackage(nullptr, *PackageName);
    UObject* Asset = Package ? FindObject<UObject>(Package, *FPackageName::GetShortName(PackageName)) : nullptr;
    if (IsValid(Asset) && Asset->IsAsset())
    {
        bool bReferenced = false, bReferencedByUndo = false;
        FReferencerInformationList Memory;
        McpGatherReferencers(Asset, bReferenced, bReferencedByUndo, Memory);
        for (const FReferencerInformation& Info : Memory.ExternalReferences)
        {
            // A referencer already deleted and waiting for garbage collection breaks nothing.
            const UPackage* RefPackage = IsValid(Info.Referencer) ? McpReferencerPackage(Info.Referencer) : nullptr;
            if (!RefPackage || RefPackage == GetTransientPackage() || RefPackage->HasAnyFlags(RF_Transient)) continue;
            if (RefPackage->GetName().StartsWith(TEXT("/Engine/Transient"))) continue;
            const FString User = McpReferencerOutside(RefPackage->GetName(), PackageName, DeleteSet);
            if (!User.IsEmpty()) Outside.AddUnique(User);
        }
    }
    McpTellUsers(Outside);
    return Outside;
}

// The packages outside DeleteSet that reference each asset under Folder, keyed by that asset's package and told as the
// caller may be told of them (McpTellUsers): a folder delete removes them all, and one that stops partway has still
// broken the users of what it removed. Each asset's registry referencers count, and the memory referencers of the loaded
// ones (an actor placed in the open level from a Blueprint in the folder, a material instance made over one of its
// materials).
inline TMap<FString, TArray<FString>> McpOutsideReferencersOfFolder(const FString& Folder, const TArray<FString>& DeleteSet)
{
    TArray<FAssetData> Assets;
    FAssetRegistryModule::GetRegistry().GetAssetsByPath(FName(*Folder), Assets, /*bRecursive=*/true);
    TMap<FString, TArray<FString>> Outside;
    const auto Told = [&Outside]()
    {
        for (TPair<FString, TArray<FString>>& Each : Outside) McpTellUsers(Each.Value);
        return Outside;
    };
    TArray<UObject*> Loaded;
    for (const FAssetData& Asset : Assets)
    {
        const FString Package = Asset.PackageName.ToString();
        TArray<FAssetIdentifier> Refs;
        FAssetRegistryModule::GetRegistry().GetReferencers(FAssetIdentifier(Asset.PackageName), Refs, UE::AssetRegistry::EDependencyCategory::Package);
        for (const FAssetIdentifier& Ref : Refs)
        {
            const FString User = McpReferencerOutside(Ref.PackageName.ToString(), Package, DeleteSet);
            if (!User.IsEmpty()) Outside.FindOrAdd(Package).AddUnique(User);
        }
        if (UPackage* Found = FindPackage(nullptr, *Package))
        {
            if (UObject* Object = FindObject<UObject>(Found, *FPackageName::GetShortName(Package)); IsValid(Object)) Loaded.Add(Object);
        }
    }
    if (Loaded.Num() == 0) return Told();
    const auto OutsideName = [&Folder, &DeleteSet](const UObject* Referencer) {
        const UPackage* RefPackage = IsValid(Referencer) ? McpReferencerPackage(Referencer) : nullptr;
        if (!RefPackage || RefPackage == GetTransientPackage() || RefPackage->HasAnyFlags(RF_Transient)) return FString();
        const FString RefName = RefPackage->GetName();
        return RefName.StartsWith(TEXT("/Engine/Transient")) ? FString() : McpReferencerOutside(RefName, Folder, DeleteSet);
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
    if (!Users.ContainsByPredicate([&OutsideName](const UObject* User) { return !OutsideName(User).IsEmpty(); })) return Told();
    for (UObject* Object : Loaded)
    {
        for (const UObject* User : FReferencerFinder::GetAllReferencers(Referencees(Object), nullptr)) AddOutside(Object, User);
    }
    return Told();
}

// Whether content outside the active caller's paths uses an asset under Folder (DeleteSet as above). A caller held to
// paths never deletes such a folder, whatever named it: that content would break. False for a caller held to no paths,
// and for a path no asset lies under.
inline bool McpFolderUsedOutsideCaller(const FString& Folder, const TArray<FString>& DeleteSet)
{
    if (!McpCapabilityPrincipal::ActiveRequestIsPathRestricted()) return false;
    for (const TPair<FString, TArray<FString>>& Each : McpOutsideReferencersOfFolder(Folder, DeleteSet))
    {
        if (McpUsedOutsideCaller(Each.Value)) return true;
    }
    return false;
}

// Who outside DeleteSet uses Path: an asset's referencers, or of a folder each package with the folder's assets it uses
// (content outside the caller's paths stays the one placeholder McpUsedOutsideCaller knows).
inline TArray<FString> McpOutsideUsers(const FString& Path, const TArray<FString>& DeleteSet)
{
    if (!UEditorAssetLibrary::DoesDirectoryExist(Path)) return McpOutsideReferencers(Path, DeleteSet);
    TMap<FString, TArray<FString>> Uses;
    for (const TPair<FString, TArray<FString>>& Each : McpOutsideReferencersOfFolder(Path, DeleteSet))
    {
        for (const FString& User : Each.Value) Uses.FindOrAdd(User).Add(FPackageName::GetShortName(Each.Key));
    }
    TArray<FString> Users;
    for (const TPair<FString, TArray<FString>>& Each : Uses)
    {
        Users.Add(McpUsedOutsideCaller({Each.Key}) ? Each.Key : FString::Printf(TEXT("%s, which uses %s"), *Each.Key, *FString::Join(Each.Value, TEXT(" + "))));
    }
    return Users;
}

// The round each of several assets goes in when they are deleted together, Users[i] being which of them use asset i: after all
// of those, so that one that cannot be deleted still has what it needs. Assets that use each other (two Blueprints that cast
// to each other, a mesh and its physics asset) share a round.
inline TArray<int32> McpDeleteRounds(const TArray<TArray<int32>>& Users)
{
    const TArray<int32> Group = McpStrongComponents(Users);
    TArray<int32> ByGroup, GroupRound, Rounds;
    for (int32 Index = 0; Index < Users.Num(); ++Index) ByGroup.Add(Index);
    ByGroup.StableSort([&Group](int32 A, int32 B) { return Group[A] < Group[B]; });
    GroupRound.Init(0, Users.Num());
    for (const int32 Index : ByGroup)
    {
        for (const int32 User : Users[Index]) // a user's group has the lower number, so its round stands already
        {
            if (Group[User] != Group[Index]) GroupRound[Group[Index]] = FMath::Max(GroupRound[Group[Index]], GroupRound[Group[User]] + 1);
        }
    }
    for (const int32 Each : Group) Rounds.Add(GroupRound[Each]);
    return Rounds;
}

// Takes out of DeleteSet every path something outside it still uses, as UsersOf tells them (with bOnlyOutsideCaller, only one
// content outside the caller's paths uses: a forced delete), handing each to Kept(Index, Users) first. Until nothing changes: an
// asset used only by one this keeps is outside-referenced in turn, and one pass deleted it and left the kept asset
// pointing at nothing.
template <typename TKept>
void McpKeepOutsideReferenced(TArray<FString>& DeleteSet, TKept&& Kept,
                              TArray<FString> (*UsersOf)(const FString&, const TArray<FString>&) = &McpOutsideReferencers, const bool bOnlyOutsideCaller = false)
{
    // A caller held to no paths has nothing outside them: a forced delete keeps nothing.
    for (bool bKeptOne = !bOnlyOutsideCaller || McpCapabilityPrincipal::ActiveRequestIsPathRestricted(); bKeptOne;)
    {
        bKeptOne = false;
        for (int32 Index = DeleteSet.Num() - 1; Index >= 0; --Index)
        {
            TArray<FString> Users = UsersOf(DeleteSet[Index], DeleteSet);
            if (bOnlyOutsideCaller ? McpUsedOutsideCaller(Users) : Users.Num() > 0)
            {
                Kept(Index, MoveTemp(Users));
                DeleteSet.RemoveAt(Index);
                bKeptOne = true;
            }
        }
    }
}

// For a caller held to paths, takes out of DeleteSet each folder holding an asset that content outside its paths uses
// (McpFolderUsedOutsideCaller), handing it to Kept(Folder) first: force or not.
template <typename TKept>
void McpKeepFoldersUsedOutsideCaller(TArray<FString>& DeleteSet, TKept&& Kept)
{
    for (int32 Index = DeleteSet.Num() - 1; Index >= 0 && McpCapabilityPrincipal::ActiveRequestIsPathRestricted(); --Index)
    {
        if (McpFolderUsedOutsideCaller(DeleteSet[Index], DeleteSet))
        {
            Kept(DeleteSet[Index]);
            DeleteSet.RemoveAt(Index);
        }
    }
}
