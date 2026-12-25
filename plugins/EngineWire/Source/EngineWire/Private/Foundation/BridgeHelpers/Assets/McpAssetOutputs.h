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
#include "Core/Compatibility/McpPackageCompat.h"
#include "Foundation/BridgeHelpers/Security/McpProjectFileWrite.h"
#include "HAL/FileManager.h"
#include "UObject/Linker.h"
#include "Safety/McpSafeOperationsAssetSave.h"
#include "UObject/StrongObjectPtr.h"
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
  OutError.Reset();
  OutCode.Reset();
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

// Validate class, ownership and external references before computing a replacement.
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

// An engine save can fail after touching a file. Do not overwrite a later writer's file to undo it.
struct FMcpOutputFileBefore
{
  FString File;
  TArray<uint8> Bytes;
  FMcpProjectFileStamp Was;

  bool Keep(const FString& PackagePath, bool bReplacing, FString& Why)
  {
    // Temporary packages have no backing file and are refused by the save wrapper.
    if (PackagePath.StartsWith(TEXT("/Temp/"))) return true;
    if (!FPackageName::TryConvertLongPackageNameToFilename(PackagePath, File, FPackageName::GetAssetPackageExtension())) return false;
    File = FPaths::ConvertRelativePathToFull(File);
    for (const TCHAR* Ext : {TEXT("uexp"), TEXT("ubulk"), TEXT("uptnl"), TEXT("umap")}) {
      if (IFileManager::Get().FileExists(*FPaths::ChangeExtension(File, Ext))) {
        Why = TEXT("Choose a fresh output: the destination is a multi-file package or a map."); return false;
      }
    }
    if (IFileManager::Get().FileSize(*File) > 256LL * 1024 * 1024) {
      Why = TEXT("Choose a fresh output: the existing file exceeds the 256 MiB recovery limit."); return false;
    }
    if (!McpReadProjectFile(File, Bytes, Was, Why)) return false;
    if (Was.bValid != bReplacing) { Why = TEXT("The output on disk does not match the loaded destination."); return false; }
    return !Was.bValid || McpMayChangeProjectFile(File, Was, Why);
  }

  bool Restore(UPackage& Package, FString& Why) const
  {
    if (File.IsEmpty()) return true;
    FMcpProjectFileStamp Current, Restored;
    TArray<uint8> Now;
    if (McpReadProjectFile(File, Now, Current, Why)) {
      if (Was.bValid == Current.bValid && Bytes == Now) return true;
      if (Current.bValid && !Now.IsEmpty() && McpPackageFileIsLastSave(Now, Package)) {
        ResetLoaders(&Package);
        if (!Was.bValid) return McpRemoveProjectFile(File, Current, Why);
        if (McpReplaceProjectFile(File, Bytes, Current, Restored, Why) &&
            McpReadProjectFile(File, Now, Current, Why) && Current.Same(Restored) && Now == Bytes) return true;
      }
    }
    Why = TEXT("Could not verify the previous file at ") + File + TEXT(". ") + Why;
    if (Was.bValid) {
      const FString Aside = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("EngineWire/OutputRecovery") /
          FGuid::NewGuid().ToString() / FPaths::GetCleanFilename(File));
      FString Error;
      Why += McpReplaceProjectFile(Aside, Bytes, {}, Restored, Error) ? TEXT(" Recovery copy: ") + Aside : TEXT(" Backup failed: ") + Error;
    }
    return false;
  }
};

// Hold the previous asset until placement and the requested save have both succeeded.
static inline bool McpMoveStagedToOutput(UObject *Staged, const FString &PackagePath, const UClass *Kind, const UObject *Source, bool &bOutReplaced,
                                         FString &OutError, FString &OutCode, bool bSave = true)
{
  bOutReplaced = false;
  UObject* Old = nullptr;
  if (!Staged || !Staged->IsA(Kind) || Staged->GetOutermost() != GetTransientPackage()) {
    OutCode = TEXT("INVALID_OUTPUT"); OutError = TEXT("Expected a staged output of the requested class."); return false;
  }
  if (!McpCheckOwnOutputFree(PackagePath, Kind, Source, Old, OutError, OutCode)) return false;
  UPackage* Package = Old ? Old->GetOutermost() : McpCreatePackageForNewAsset(PackagePath, OutError, OutCode);
  if (!Package) return false;
  const FString Name = FPackageName::GetShortName(PackagePath);
  if (Old && (!bSave || Package->IsDirty() || Old->GetName() != Name || Package->GetName() != PackagePath)) {
    OutCode = TEXT("REPLACE_FAILED"); OutError = TEXT("A replacement requires a clean saved destination and save true."); return false;
  }
  FMcpOutputFileBefore Before;
  if (bSave && !Before.Keep(PackagePath, Old != nullptr, OutError)) {
    OutCode = TEXT("BACKUP_FAILED");
    if (OutError.IsEmpty()) OutError = TEXT("Could not preserve the prior file. Choose a fresh destination.");
    return false;
  }
  const ERenameFlags Flags = REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty;
  TStrongObjectPtr<UObject> Keep;
  TStrongObjectPtr<UObject> Incoming(Staged);
  if (Old) {
    bool bReferenced = false, bByUndo = false;
    FReferencerInformationList Info;
    ObjectTools::GatherObjectReferencersForDeletion(Old, bReferenced, bByUndo, &Info);
    if (!bReferenced && !bByUndo) Keep.Reset(Old);
    if (bReferenced || bByUndo || !Old->Rename(*MakeUniqueObjectName(GetTransientPackage(), Old->GetClass()).ToString(), GetTransientPackage(), Flags)) {
      OutCode = TEXT("REPLACE_FAILED"); OutError = TEXT("The previous output is in use or could not be moved aside."); return false;
    }
  }
  const bool bMoved = Staged->Rename(*Name, Package, Flags);
  const bool bPlaced = bMoved && Staged->GetOuter() == Package && Staged->GetName() == Name;
  if (bPlaced) {
    Staged->SetFlags(RF_Public | RF_Standalone | RF_Transactional);
    Staged->ClearFlags(RF_Transient);
    Package->MarkPackageDirty();
    if (!bSave || McpSafeOperations::McpSafeAssetSave(Staged)) {
      if (Old) Old->ClearFlags(RF_Standalone | RF_Public);
      else if (!bSave) FAssetRegistryModule::AssetCreated(Staged);
      bOutReplaced = Old != nullptr;
      return true;
    }
  }
  FString DiskError;
  const bool bDisk = !bPlaced || Before.Restore(*Package, DiskError);
  if (bPlaced && !Old && !Before.File.IsEmpty()) FAssetRegistryModule::AssetDeleted(Staged);
  bool bRestored = !bMoved || Staged->Rename(*MakeUniqueObjectName(GetTransientPackage(), Staged->GetClass()).ToString(), GetTransientPackage(), Flags);
  if (bRestored) Staged->ClearFlags(RF_Standalone | RF_Public);
  if (Old && bRestored) bRestored = Old->Rename(*Name, Package, Flags) && Old->GetOuter() == Package;
  bRestored &= bDisk;
  if (bRestored && Old) Package->SetDirtyFlag(false);
  OutCode = !bRestored ? TEXT("ROLLBACK_FAILED") : bPlaced ? TEXT("SAVE_FAILED") : TEXT("RENAME_FAILED");
  OutError = bRestored ? TEXT("Could not publish the staged asset; the previous destination was retained.")
                       : FString::Printf(TEXT("Could not restore the output. Inspect %s before saving."), *GetPathNameSafe(Old));
  if (!DiskError.IsEmpty()) OutError += TEXT(" ") + DiskError;
  return false;
}

// A staged output the compile refuses: no longer kept alive for itself (RF_Standalone), so the garbage collector takes it
// once nothing holds it, and the path it was meant for keeps what it had.
static inline void McpDiscardStaged(UObject *Staged)
{
  if (Staged && Staged->GetOutermost() == GetTransientPackage())
  {
    Staged->ClearFlags(RF_Public | RF_Standalone);
  }
}
