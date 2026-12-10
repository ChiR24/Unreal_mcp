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

// PackagePath freed for a Kind the compile makes there anew (a copy of its source, a new package): McpCheckOwnOutputPath,
// then a Kind already there deleted and moved out of its package, so the new one can take the name (bOutReplaced true).
// REPLACE_FAILED, naming the users, while anything still uses it: deleting it would leave that pointing at nothing.
static inline bool McpFreeOwnOutputPath(const FString &PackagePath, const UClass *Kind, const UObject *Source, bool &bOutReplaced, FString &OutError,
                                        FString &OutCode)
{
  bOutReplaced = false;
  UObject *Existing = nullptr;
  if (!McpCheckOwnOutputPath(PackagePath, Kind, Source, Existing, OutError, OutCode))
  {
    return false;
  }
  if (!Existing)
  {
    return true;
  }
  const TArray<FString> Users = McpOutsideReferencers(PackagePath, {PackagePath});
  // The editor's own reference check also sees what only memory holds; its refusal is a message dialog, which the
  // engine answers by itself only while unattended.
  TGuardValue<bool> Unattended(GIsRunningUnattendedScript, true);
  if (Users.Num() > 0 || !ObjectTools::DeleteSingleObject(Existing, /*bPerformReferenceCheck=*/true))
  {
    OutError = FString::Printf(TEXT("%s could not be replaced: %s still uses it. Give another output path, or remove that use first. Nothing was changed."),
                               *PackagePath, Users.Num() > 0 ? *FString::Join(Users, TEXT(", ")) : TEXT("another asset or a placed actor"));
    OutCode = TEXT("REPLACE_FAILED");
    return false;
  }
  // A deleted asset stays in memory under its name (the undo buffer can hold it), so it moves out of its package, as the
  // editor's own consolidate moves a replaced asset.
  Existing->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);
  bOutReplaced = true;
  return true;
}
