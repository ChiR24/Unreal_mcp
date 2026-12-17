#pragma once

#include "CoreMinimal.h"

// compile_glass's durable-write rollback (McpGlassHandlers.cpp): the compile saves its texture and instances to disk,
// which editor undo cannot take back. Before the first save this snapshots the package files of every asset the call
// is about to overwrite, so a save failing part-way puts the bytes back: an asset the compile overwrote is restored,
// one it made is deleted, and the answer says when even that could not be done.
namespace McpGlass {
class FPackageSnapshots {
public:
  // Reads the on-disk bytes of each asset's package files (.uasset and the .uexp/.ubulk/.uptnl sidecars) before any
  // of them is saved over. Call after the in-memory mutation, before the first save: the disk does not change until then.
  void Capture(const TArray<UObject *> &Assets);

  // Puts the captured bytes back for the assets that were actually saved. True when every file is as it was (or gone,
  // for an asset the compile made); false with OutError naming what could not be restored.
  bool Restore(const TArray<UObject *> &Saved, FString &OutError) const;

private:
  struct FFileBytes {
    FString Path;
    TArray<uint8> Bytes;
  };
  struct FAssetSnapshot {
    FString BaseFile; // the package file base, no extension
    TArray<FFileBytes> Existed; // every package file present at capture, with its bytes
  };
  TMap<FString, FAssetSnapshot> ByPackage; // package name -> snapshot
};

// Saves the assets in order. On the first failure the ones already written are put back byte for byte (assets the
// compile made are deleted) and false is returned; OutWhy names the failed save and whether the disk rollback completed.
bool SaveAssetsWithRollback(const TArray<UObject *> &Assets, FString &OutWhy);
} // namespace McpGlass
