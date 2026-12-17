// Copyright (c) 2025 EngineWire Contributors
//
// The Physics pack's director actors (McpPhysicsDirector.h).

#include "McpPhysicsDirector.h"

#include "Algo/AnyOf.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "Engine/Blueprint.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPAssetLoad.h"
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "GameFramework/Actor.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"
#include "UObject/UObjectHash.h"

namespace McpPhysicsDirector
{
namespace
{
/** Name made a valid asset name: every character outside letters, digits and '_' becomes '_'. */
FString DirAssetName(const FString& Name)
{
    FString Out;
    for (const TCHAR Ch : Name)
    {
        Out.AppendChar(FChar::IsAlnum(Ch) || Ch == TEXT('_') ? Ch : TEXT('_'));
    }
    return Out.IsEmpty() ? FString(TEXT("Director")) : Out;
}

/** Whether Package is a level loaded in World, or one of its one-file-per-actor packages the editor holds the actor of
 *  (ActorFileHeld: Claim's iterator then sees it, or it was deleted there). An actor file of a loaded map whose actor is
 *  not loaded (a World Partition region the editor has not loaded, or has just unloaded) still places an instance on
 *  disk. */
bool DirLoadedLevelPackage(const FString& Package, const TArray<FString>& Loaded)
{
    if (Loaded.Contains(Package))
    {
        return true;
    }
    const bool bOfLoadedMap = Loaded.ContainsByPredicate([&Package](const FString& Map) {
        return Package.StartsWith(ULevel::GetExternalActorsPath(Map) + TEXT("/"));
    });
    return bOfLoadedMap && ActorFileHeld(Package);
}

/** The saved levels, not loaded in World, that place an instance of Blueprint: maps, or actor files of one. */
TArray<FString> DirSavedLevels(const UBlueprint& Blueprint, UWorld& World)
{
    TArray<FString> Loaded;
    for (const ULevel* Level : World.GetLevels())
    {
        if (Level)
        {
            Loaded.AddUnique(Level->GetOutermost()->GetName());
        }
    }
    const FString Own = Blueprint.GetOutermost()->GetName();
    TArray<FAssetIdentifier> Refs;
    FAssetRegistryModule::GetRegistry().GetReferencers(FAssetIdentifier(FName(*Own)), Refs, UE::AssetRegistry::EDependencyCategory::Package);
    TArray<FString> Out;
    for (const FAssetIdentifier& Ref : Refs)
    {
        const FString Package = Ref.PackageName.ToString();
        if (Package.IsEmpty() || Package == Own || DirLoadedLevelPackage(Package, Loaded))
        {
            continue;
        }
        FString File;
        const bool bActorFile = Package.Contains(TEXT("/__ExternalActors__/"));
        if (bActorFile || (FPackageName::DoesPackageExist(Package, &File) && File.EndsWith(FPackageName::GetMapPackageExtension())))
        {
            Out.AddUnique(Package);
        }
    }
    return Out;
}
} // namespace

UBlueprint* ActorBlueprint(const FString& Path, bool bMake, const TCHAR* Role, FString& Why, FString& Code)
{
    FString Normalized, Error;
    if (UBlueprint* Found = LoadBlueprintAsset(Path, Normalized, Error))
    {
        if (!FBlueprintEditorUtils::IsActorBased(Found))
        {
            Why = FString::Printf(TEXT("%s is not an Actor Blueprint: the %s is an actor placed in the level."), *Path, Role);
            Code = TEXT("NOT_AN_ACTOR_BLUEPRINT");
            return nullptr;
        }
        return Found;
    }
    if (!bMake)
    {
        Why = Error.IsEmpty() ? FString::Printf(TEXT("No Blueprint at %s."), *Path) : Error;
        Code = TEXT("BLUEPRINT_NOT_FOUND");
        return nullptr;
    }
    const FString PackagePath = FPackageName::ObjectPathToPackageName(Path);
    UPackage* Package = McpCreatePackageForNewAsset(PackagePath, Why, Code);
    UBlueprint* Made = Package ? McpNewBlueprint(Package, *FPackageName::GetShortName(PackagePath), AActor::StaticClass()) : nullptr;
    if (!Made)
    {
        Why = Why.IsEmpty() ? FString::Printf(TEXT("Could not make an Actor Blueprint at %s."), *PackagePath) : Why;
        Code = Code.IsEmpty() ? TEXT("CREATE_FAILED") : Code;
        return nullptr;
    }
    FAssetRegistryModule::AssetCreated(Made);
    Made->MarkPackageDirty();
    return Made;
}

bool CanHoldActorBlueprint(const FString& Path, const TCHAR* Role, FString& Why, FString& Code)
{
    if (ActorBlueprint(Path, false, Role, Why, Code))
    {
        return true;
    }
    if (Code != TEXT("BLUEPRINT_NOT_FOUND") || !McpCheckNewAssetPath(FPackageName::ObjectPathToPackageName(Path), Why, Code))
    {
        return false;
    }
    Why.Reset(), Code.Reset(); // room for a new one: nothing to refuse
    return true;
}

bool AuthoredAndSaved(const McpBlueprintBehaviour::FAuthorResult& Authored, const UBlueprint& Blueprint, FString& Why, FString& Code)
{
    if (!Authored.bApplied)
    {
        Why = Authored.Message, Code = Authored.ErrorCode;
        return false;
    }
    if (!GetJsonBoolField(Authored.Report, TEXT("saved")))
    {
        Why = FString::Printf(TEXT("%s was written but could not be saved."), *Blueprint.GetPathName());
        Code = TEXT("SAVE_FAILED");
        return false;
    }
    return true;
}

FString OwnBlueprintPath(const UWorld& World, const FString& Root, const FString& Name, int32 Nth)
{
    const FString Level = DirAssetName(FPackageName::GetShortName(World.GetOutermost()->GetName()));
    const FString Suffix = Nth > 1 ? FString::Printf(TEXT("_%d"), Nth) : FString();
    return FString::Printf(TEXT("%s/%s/BP_%s%s"), *Root, *Level, *DirAssetName(Name), *Suffix);
}

bool Claim(const UBlueprint& Blueprint, UWorld& World, TFunctionRef<bool(const AActor&)> IsOwn, const TCHAR* Role, FString& Why, FString& Code,
           const TCHAR* PathParam)
{
    UClass* Class = Blueprint.GeneratedClass;
    if (!Class)
    {
        return true;
    }
    TArray<FString> Named;
    int32 Hidden = 0;
    // every loaded level, hidden ones too: the default iterator skips a sublevel hidden in the editor, which still runs
    for (TActorIterator<AActor> It(&World, Class, EActorIteratorFlags::SkipPendingKill); It; ++It)
    {
        if (!IsValid(*It) || IsOwn(**It))
        {
            continue;
        }
        if (McpCapabilityPrincipal::ActiveRequestPermitsObject(*It))
        {
            Named.Add(It->GetActorLabel());
        }
        else
        {
            ++Hidden;
        }
    }
    for (const FString& Level : DirSavedLevels(Blueprint, World))
    {
        if (McpCapabilityPrincipal::ActiveRequestPermitsPath(Level))
        {
            Named.Add(Level);
        }
        else
        {
            ++Hidden;
        }
    }
    if (Named.IsEmpty() && Hidden == 0)
    {
        return true;
    }
    FString Users = FString::Join(Named, TEXT(", "));
    if (Hidden > 0)
    {
        Users += FString::Printf(TEXT("%s%d more outside the paths this caller may see"), Users.IsEmpty() ? TEXT("") : TEXT(", and "), Hidden);
    }
    Why = FString::Printf(TEXT("%s already serves %s. The %s's data is written as that class's defaults, so this compile would change those too: "
                               "give this %s a Blueprint of its own (%s), or leave %s out for one made for it."),
                          *Blueprint.GetPathName(), *Users, Role, Role, PathParam, PathParam);
    Code = TEXT("BLUEPRINT_IN_USE");
    return false;
}

bool ActorFileHeld(const FString& Package)
{
    const UPackage* File = FindPackage(nullptr, *Package);
    const AActor* Actor = nullptr;
    if (File)
    {
        // the actor is the object the file is the external package of (its outer is its level)
        ForEachObjectWithPackage(File, [&Actor](UObject* Object) {
            Actor = Cast<AActor>(Object);
            return Actor == nullptr;
        }, MCP_GET_OBJECTS_NO_NESTED);
    }
    const ULevel* Level = Actor ? Actor->GetLevel() : nullptr;
    // valid and out of its level's list is World Partition's unload: the actor waits for garbage collection, not the level
    return Actor && (!IsValid(Actor) || (Level && Algo::AnyOf(Level->Actors, [Actor](const AActor* Each) { return Each == Actor; })));
}

AActor* Placed(UWorld& World, UClass* Class, const FString& Name)
{
    if (Name.IsEmpty() || !Class)
    {
        return nullptr;
    }
    AActor* Named = FindActorByNameInWorldForMcp(&World, Name, true);
    return Named && Named->IsA(Class) ? Named : nullptr;
}

FPlacedAgain::FPlacedAgain(AActor* Actor)
    : World(Actor ? Actor->GetWorld() : nullptr), Weak(Actor), Class(Actor ? Actor->GetClass() : nullptr), Label(Actor ? Actor->GetActorLabel() : FString())
{
}

AActor* FPlacedAgain::Find(UWorld* Now) const
{
    if (!Now || Now != World.Get())
    {
        return nullptr; // another level is open: the one compiled is no longer what the editor holds
    }
    return Weak.IsValid() ? Weak.Get() : Placed(*Now, Class.Get(), Label);
}

AActor* Find(UWorld& World, UClass* Class, const FString& Name, const TCHAR* Role, FString& Why, FString& Code)
{
    if (!Name.IsEmpty())
    {
        AActor* Named = Placed(World, Class, Name);
        Why = Named ? FString() : FString::Printf(TEXT("No placed %s named %s in the level."), Role, *Name);
        Code = Named ? FString() : TEXT("ACTOR_NOT_FOUND");
        return Named;
    }
    TArray<AActor*> Seen;
    for (TActorIterator<AActor> It(&World, Class, EActorIteratorFlags::SkipPendingKill); It; ++It)
    {
        if (IsValid(*It) && McpCapabilityPrincipal::ActiveRequestPermitsObject(*It))
        {
            Seen.Add(*It);
        }
    }
    if (Seen.Num() == 1)
    {
        return Seen[0];
    }
    TArray<FString> Labels;
    for (const AActor* Each : Seen)
    {
        Labels.Add(Each->GetActorLabel());
    }
    Why = Seen.IsEmpty() ? FString::Printf(TEXT("No placed %s in the level."), Role)
                         : FString::Printf(TEXT("%d %ss are placed (%s): name one with actorName."), Seen.Num(), Role, *FString::Join(Labels, TEXT(", ")));
    Code = Seen.IsEmpty() ? TEXT("ACTOR_NOT_FOUND") : TEXT("AMBIGUOUS_DIRECTOR");
    return nullptr;
}
} // namespace McpPhysicsDirector
