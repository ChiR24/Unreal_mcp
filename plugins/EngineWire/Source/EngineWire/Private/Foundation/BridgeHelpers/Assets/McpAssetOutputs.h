// Copyright (c) 2025 EngineWire Contributors
#pragma once

// A compiler's output: the asset it writes at a path the caller names or the compiler derives, where an earlier compile
// may have left one of the same kind. That one is replaced; any other asset there is refused, since writing over it at
// its name (NewObject, or an engine creator that makes one) brings the editor down, and deleting it would throw away
// what the caller never asked to change. Handlers that write such an output ask these, before any work.

#include "CoreMinimal.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetReferencers.h"
#include "CoreGlobals.h"
#include "ObjectTools.h"
#include "Templates/UnrealTemplate.h"

// Whether a compiler may write its own kind of asset (Kind) at PackagePath: McpCheckNewAssetPath's checks (engine
// content, the caller's paths, a name the engine stops on), except that an asset already there passes when it is a Kind
// (OutExisting is then that asset, which the compile replaces). Another kind of asset there is ASSET_EXISTS, and Source,
// the asset the compile reads, is INVALID_ARGUMENT: it is never replaced by what is made from it.
static inline bool McpCheckOwnOutputPath(const FString &PackagePath, const UClass *Kind, const UObject *Source, UObject *&OutExisting, FString &OutError,
                                         FString &OutCode)
{
  OutExisting = nullptr;
  if (McpCheckNewAssetPath(PackagePath, OutError, OutCode))
  {
    return true;
  }
  if (OutCode != TEXT("ASSET_ALREADY_EXISTS"))
  {
    return false;
  }
  const UPackage *Loaded = FindPackage(nullptr, *PackagePath);
  UObject *Existing = Loaded ? Loaded->FindAssetInPackage() : nullptr;
  Existing = Existing ? Existing : McpLoadAsset(PackagePath);
  if (Existing && Source && Existing->GetOutermost() == Source->GetOutermost())
  {
    OutError = FString::Printf(TEXT("%s is the asset this compile reads from; give another output path. Nothing was changed."), *PackagePath);
    OutCode = TEXT("INVALID_ARGUMENT");
    return false;
  }
  if (Existing && Kind && Existing->IsA(Kind))
  {
    OutExisting = Existing;
    OutError.Reset();
    OutCode.Reset();
    return true;
  }
  OutError = FString::Printf(TEXT("%s already holds %s, which is not a %s; give another output path. Nothing was changed."), *PackagePath,
                             Existing ? *FString::Printf(TEXT("a %s"), *Existing->GetClass()->GetName()) : TEXT("an asset that does not load"),
                             Kind ? *Kind->GetName() : TEXT("generated asset"));
  OutCode = TEXT("ASSET_EXISTS");
  return false;
}

// McpFreeOwnOutputPath's checks without its delete, for a compile that writes its output elsewhere first and replaces
// only once that is known good: McpCheckOwnOutputPath, then REPLACE_FAILED, naming the users, while anything still uses
// the Kind already there (OutExisting, which the compile will replace). Handlers ask this before any work.
static inline bool McpCheckOwnOutputFree(const FString &PackagePath, const UClass *Kind, const UObject *Source, UObject *&OutExisting, FString &OutError,
                                         FString &OutCode)
{
  if (!McpCheckOwnOutputPath(PackagePath, Kind, Source, OutExisting, OutError, OutCode))
  {
    return false;
  }
  if (!OutExisting)
  {
    return true;
  }
  const TArray<FString> Users = McpOutsideReferencers(PackagePath, {PackagePath});
  if (Users.Num() > 0)
  {
    OutError = FString::Printf(TEXT("%s could not be replaced: %s still uses it. Give another output path, or remove that use first. Nothing was changed."),
                               *PackagePath, *FString::Join(Users, TEXT(", ")));
    OutCode = TEXT("REPLACE_FAILED");
    return false;
  }
  return true;
}

// PackagePath freed for a Kind the compile makes there anew (a copy of its source, a new package): McpCheckOwnOutputFree,
// then a Kind already there deleted and moved out of its package, so the new one can take the name (bOutReplaced true).
// REPLACE_FAILED, naming the users, while anything still uses it: deleting it would leave that pointing at nothing.
static inline bool McpFreeOwnOutputPath(const FString &PackagePath, const UClass *Kind, const UObject *Source, bool &bOutReplaced, FString &OutError,
                                        FString &OutCode)
{
  bOutReplaced = false;
  UObject *Existing = nullptr;
  if (!McpCheckOwnOutputFree(PackagePath, Kind, Source, Existing, OutError, OutCode))
  {
    return false;
  }
  if (!Existing)
  {
    return true;
  }
  // The editor's own reference check also sees what only memory holds; its refusal is a message dialog, which the
  // engine answers by itself only while unattended.
  TGuardValue<bool> Unattended(GIsRunningUnattendedScript, true);
  if (!ObjectTools::DeleteSingleObject(Existing, /*bPerformReferenceCheck=*/true))
  {
    OutError = FString::Printf(TEXT("%s could not be replaced: %s still uses it. Give another output path, or remove that use first. Nothing was changed."),
                               *PackagePath, TEXT("another asset or a placed actor"));
    OutCode = TEXT("REPLACE_FAILED");
    return false;
  }
  // A deleted asset stays in memory under its name (the undo buffer can hold it), so it moves out of its package, as the
  // editor's own consolidate moves a replaced asset.
  Existing->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);
  bOutReplaced = true;
  return true;
}

// Staged, an output a compile made in the transient package and has checked, moved to PackagePath: the Kind there
// replaced as McpFreeOwnOutputPath replaces it, then Staged renamed into a new package at the path (the editor's own move
// of an asset to another package) and registered. A compile that stages its output so leaves the previous one where it
// was until the new one is known good. False, with Staged left staged, when the path cannot be freed.
static inline bool McpMoveStagedToOutput(UObject *Staged, const FString &PackagePath, const UClass *Kind, const UObject *Source, bool &bOutReplaced,
                                         FString &OutError, FString &OutCode)
{
  if (!Staged || !McpFreeOwnOutputPath(PackagePath, Kind, Source, bOutReplaced, OutError, OutCode))
  {
    return false;
  }
  UPackage *Package = McpCreatePackageForNewAsset(PackagePath, OutError, OutCode);
  if (!Package)
  {
    return false;
  }
  Staged->Rename(*FPackageName::GetShortName(PackagePath), Package, REN_DontCreateRedirectors | REN_NonTransactional);
  Staged->SetFlags(RF_Public | RF_Standalone | RF_Transactional);
  FAssetRegistryModule::AssetCreated(Staged);
  Package->MarkPackageDirty();
  return true;
}

// A staged output the compile refuses: no longer kept alive for itself (RF_Standalone), so the garbage collector takes it
// once nothing holds it, and the path it was meant for keeps what it had.
static inline void McpDiscardStaged(UObject *Staged)
{
  if (Staged)
  {
    Staged->ClearFlags(RF_Public | RF_Standalone);
  }
}
