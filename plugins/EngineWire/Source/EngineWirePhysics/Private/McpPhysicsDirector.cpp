// Copyright (c) 2025 EngineWire Contributors
//
// The Physics pack's director actors (McpPhysicsDirector.h).

#include "McpPhysicsDirector.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "EngineUtils.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPAssetLoad.h"
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "GameFramework/Actor.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Misc/PackageName.h"

namespace McpPhysicsDirector
{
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

AActor* Placed(UWorld& World, UClass* Class, const FString& Name)
{
    if (!Name.IsEmpty())
    {
        AActor* Named = FindActorByNameInWorldForMcp(&World, Name, true);
        return Named && Named->IsA(Class) ? Named : nullptr;
    }
    TActorIterator<AActor> It(&World, Class);
    return It ? *It : nullptr;
}
} // namespace McpPhysicsDirector
