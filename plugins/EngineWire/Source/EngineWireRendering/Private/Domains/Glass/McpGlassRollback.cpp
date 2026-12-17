// Copyright (c) 2025 EngineWire Contributors
// FPackageSnapshots (McpGlassRollback.h): package-file bytes captured before a compile's saves, put back when one fails.
#include "Domains/Glass/McpGlassRollback.h"

#include "Safety/McpSafeOperationsAssetSave.h"

#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"

namespace McpGlass {
namespace {
// The package file base of an object (no extension), or empty when its package is not a content file on disk.
FString BaseFileOf(const UObject *Asset) {
  const UPackage *Package = Asset ? Asset->GetOutermost() : nullptr;
  const FString Name = Package ? Package->GetName() : FString();
  const FString Ext = FPackageName::GetAssetPackageExtension();
  FString File;
  return !Name.IsEmpty() && FPackageName::TryConvertLongPackageNameToFilename(Name, File, Ext) ? File.Left(File.Len() - Ext.Len()) : FString();
}

// The extensions a saved package may occupy: the asset file itself and the split-data sidecars a 5.x save can write.
const TCHAR *const PackageExts[] = {TEXT(".uasset"), TEXT(".uexp"), TEXT(".ubulk"), TEXT(".uptnl")};
} // namespace

void FPackageSnapshots::Capture(const TArray<UObject *> &Assets) {
  for (const UObject *Asset : Assets) {
    const UPackage *Package = Asset ? Asset->GetOutermost() : nullptr;
    const FString PackageName = Package ? Package->GetName() : FString();
    const FString Base = BaseFileOf(Asset);
    if (PackageName.IsEmpty() || Base.IsEmpty() || ByPackage.Contains(PackageName)) {
      continue;
    }
    FAssetSnapshot Snap;
    Snap.BaseFile = Base;
    for (const TCHAR *Ext : PackageExts) {
      const FString Path = Base + Ext;
      TArray<uint8> Bytes;
      if (FFileHelper::LoadFileToArray(Bytes, *Path)) {
        Snap.Existed.Add({Path, MoveTemp(Bytes)});
      }
    }
    ByPackage.Add(PackageName, MoveTemp(Snap));
  }
}

bool FPackageSnapshots::Restore(const TArray<UObject *> &Saved, FString &OutError) const {
  bool bAll = true;
  TArray<FString> Lost;
  for (const UObject *Asset : Saved) {
    const UPackage *Package = Asset ? Asset->GetOutermost() : nullptr;
    const FAssetSnapshot *Snap = Package ? ByPackage.Find(Package->GetName()) : nullptr;
    if (!Snap) {
      continue;
    }
    TSet<FString> Kept;
    for (const FFileBytes &File : Snap->Existed) {
      Kept.Add(File.Path);
      if (!FFileHelper::SaveArrayToFile(File.Bytes, *File.Path)) {
        Lost.Add(File.Path);
      }
    }
    for (const TCHAR *Ext : PackageExts) {
      const FString Path = Snap->BaseFile + Ext;
      // A file the save made where capture found none goes away again: a new asset wholly, a sidecar the old bytes did not use.
      if (!Kept.Contains(Path) && IFileManager::Get().FileExists(*Path) && !IFileManager::Get().Delete(*Path, false, true, true)) {
        Lost.Add(Path);
      }
    }
  }
  bAll = Lost.IsEmpty();
  if (!bAll) {
    OutError = FString::Printf(TEXT("the disk copy of %s could not be restored"), *FString::Join(Lost, TEXT(", ")));
  }
  return bAll;
}

bool SaveAssetsWithRollback(const TArray<UObject *> &Assets, FString &OutWhy) {
  FPackageSnapshots Snapshots;
  Snapshots.Capture(Assets);
  TArray<UObject *> Saved;
  for (UObject *Asset : Assets) {
    if (!McpSafeOperations::McpSafeAssetSave(Asset)) {
      FString RollbackWhy;
      const bool bRolledBack = Snapshots.Restore(Saved, RollbackWhy);
      OutWhy = FString::Printf(TEXT("%s could not be saved%s"), *Asset->GetPathName(),
                               bRolledBack ? TEXT("; the compile's earlier saves were rolled back")
                                           : *FString::Printf(TEXT("; the rollback of the compile's earlier saves is incomplete: %s"), *RollbackWhy));
      return false;
    }
    Saved.Add(Asset);
  }
  return true;
}
} // namespace McpGlass
