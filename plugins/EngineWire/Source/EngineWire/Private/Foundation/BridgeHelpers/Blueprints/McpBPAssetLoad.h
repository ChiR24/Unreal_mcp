#pragma once

#include "AssetRegistry/AssetData.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Foundation/BridgeHelpers/Security/McpAssetPathCanonical.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "CoreMinimal.h"
#include "EditorAssetLibrary.h"
#include "Engine/Blueprint.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"

// True when PackagePath is a level (Assets is the registry's answer for it), so a Blueprint lookup ends there:
// OutBlueprint is then its level Blueprint when the level is open in the editor (the persistent level or one
// streamed into it), else null with OutError saying how to reach it. A level that is not open is never loaded.
ENGINEWIRE_API bool McpResolveLevelBlueprint(const FString &PackagePath, const TArray<FAssetData> &Assets,
                              UBlueprint *&OutBlueprint, FString &OutError);

// A Blueprint variable's default as text: exported from the class default object when the generated class has the
// variable (where the variable-default, weapon, socket and inventory writers put it; the description's DefaultValue
// stays empty for those), else that legacy DefaultValue.
FString McpBlueprintVariableDefault(const UBlueprint *Blueprint, const FBPVariableDescription &Variable);

// Attempt to locate and load a Blueprint by several heuristics. Returns nullptr
/**
 * Locate and load a Blueprint asset from a variety of request formats and
 * return the loaded Blueprint.
 *
 * Attempts to resolve the input `Req` as an exact asset path (package.object),
 * a package path (with /Game/ prepended when missing), or by querying the Asset
 * Registry for a matching package name. On success `OutNormalized` is set to a
 * normalized package path (without the object suffix) and the loaded
 * `UBlueprint*` is returned; on failure `OutError` is set and nullptr is
 * returned.
 *
 * @param Req The requested asset identifier; may be an absolute package path,
 * an object-qualified path (Package.Asset), or a short path relative to /Game
 * (e.g., "Folder/Asset" or "/Game/Folder/Asset").
 * @param OutNormalized Out parameter that will receive the normalized package
 * path for the resolved asset (no object suffix) on success.
 * @param OutError Out parameter that will receive a descriptive error message
 * if resolution or loading fails.
 * @returns The loaded `UBlueprint*` when the asset is found and loaded, or
 * `nullptr` on failure.
 */
static inline UBlueprint *LoadBlueprintAsset(const FString &Req,
                                             FString &OutNormalized,
                                             FString &OutError) {
  OutNormalized.Empty();
  OutError.Empty();
  if (Req.IsEmpty()) {
    OutError = TEXT("Empty request");
    return nullptr;
  }

  // Build normalized paths
  FString Path = McpRootedContentPath(Req);

  FString ObjectPath = Path;
  FString PackagePath = Path;

  if (Path.Contains(TEXT("."))) {
    PackagePath = Path.Left(Path.Find(TEXT(".")));
  } else {
    FString AssetName = FPaths::GetBaseFilename(Path);
    ObjectPath = Path + TEXT(".") + AssetName;
  }
  // FindObject and the registry below make an FName of the path's parts, and the engine stops on one longer than an
  // FName holds (a long name joined onto a folder by a default path): such a path names nothing, so it is absent, and
  // a new asset there is refused INVALID_PATH by McpCheckNewAssetPath.
  if (PackagePath.Len() >= NAME_SIZE || ObjectPath.Len() - PackagePath.Len() > NAME_SIZE) {
    OutError = FString::Printf(TEXT("Blueprint asset not found: %s (longer than the 1023 characters a name holds)"), *Req.Left(256));
    return nullptr;
  }
  // A path-restricted caller's name or relative path roots at /Game: what it reaches outside the caller's prefixes is
  // absent to it, neither found in memory nor loaded (McpCapabilityPrincipal::ActiveRequestPermitsReference).
  if (!McpCapabilityPrincipal::ActiveRequestPermitsReference(PackagePath)) {
    OutError = FString::Printf(TEXT("Blueprint asset not found: %s"), *Req);
    return nullptr;
  }

  // In memory first: by object path, then any Blueprint in that package (a
  // just-created one the registry has not indexed yet).
  UBlueprint* InMemory = FindObject<UBlueprint>(nullptr, *ObjectPath);
  if (!InMemory) {
    if (UPackage* Package = FindPackage(nullptr, *PackagePath)) {
      InMemory = Cast<UBlueprint>(static_cast<UObject*>(
          FindObjectWithOuter(Package, UBlueprint::StaticClass())));
    }
  }
  if (InMemory) {
    OutNormalized = PackagePath;
    return InMemory;
  }

  // From disk: Asset Registry lookup. (A UEditorAssetLibrary::DoesAssetExist
  // step used to precede it; that refuses and logs an engine error in PIE.)
  FAssetRegistryModule &ARM =
      FModuleManager::LoadModuleChecked<FAssetRegistryModule>(
          TEXT("AssetRegistry"));
  TArray<FAssetData> Results;
  ARM.Get().GetAssetsByPackageName(FName(*PackagePath), Results);
  // A level's Blueprint is its level script, held by the level rather than the
  // package, so a level path reaches it without the L.L:PersistentLevel.L spelling.
  UBlueprint *LevelBP = nullptr;
  if (McpResolveLevelBlueprint(PackagePath, Results, LevelBP, OutError)) {
    OutNormalized = LevelBP ? PackagePath : FString();
    return LevelBP;
  }
  // GetAsset loads the asset when it is not in memory yet.
  if (UBlueprint* BP = Results.Num() > 0 ? Cast<UBlueprint>(Results[0].GetAsset()) : nullptr) {
    OutNormalized = Results[0].PackageName.ToString();
    return BP;
  }

  // A path that names no Blueprint: the Blueprints of that name elsewhere, since a wrong folder is the usual slip
  // (BP_Rider asked for under /Game/Blueprints while it lives under /Game/Blueprints/Core).
  FARFilter Filter;
  MCP_AR_FILTER_ADD_CLASS(Filter, UBlueprint::StaticClass());
  Filter.bRecursiveClasses = true;
  TArray<FAssetData> Blueprints;
  ARM.Get().GetAssets(Filter, Blueprints);
  const FName Wanted(*FPaths::GetBaseFilename(PackagePath));
  TArray<FString> Elsewhere;
  for (const FAssetData &Each : Blueprints) {
    if (Each.AssetName == Wanted && Elsewhere.Num() < 5 &&
        McpCapabilityPrincipal::ActiveRequestPermitsReference(Each.PackageName.ToString())) {
      Elsewhere.Add(Each.PackageName.ToString());
    }
  }
  OutError = Elsewhere.Num() > 0
                 ? FString::Printf(TEXT("Blueprint asset not found: %s; Blueprints of that name: %s"), *Req,
                                   *FString::Join(Elsewhere, TEXT(", ")))
                 : FString::Printf(TEXT("Blueprint asset not found: %s"), *Req);
  return nullptr;
}
