#include "Domains/Level/Lifecycle/McpLevelDeletion.h"
#include "Domains/Level/Copy/McpLevelCopyOperations.h"
#include "Domains/Level/Lifecycle/McpLevelPathSafety.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Safety/McpSafeOperationsLevelSave.h"

#include "AssetRegistry/IAssetRegistry.h"
#include "Engine/LevelStreaming.h"
#include "Engine/World.h"
#include "PackageTools.h"
#include "UObject/Package.h"

// A level streams another through a ULevelStreaming that the level's own file holds. Removing the streaming level from
// the open world in memory left every saved level that streams the deleted one pointing at a file that is gone: each
// load of it then logs "Failed to find streaming level package file" and raises a notification, and a sublevel made with
// create_sublevel (which saves the level it streams into) always left one behind.
namespace McpLevelHandlers {
namespace {
bool McpStreamsLevel(const ULevelStreaming* Streaming, const FString& LongPackageName, const FString& ObjectPath) {
  const FString Package = Streaming ? Streaming->GetWorldAssetPackageFName().ToString() : FString();
  return !Package.IsEmpty() && (Package == LongPackageName || Package == ObjectPath);
}
} // namespace

void RemoveSavedStreamingReferences(const FString& LongPackageName, const FString& ObjectPath,
                                    bool bEditorWorldWasDirty, FMcpStreamingReferenceCleanup& Out) {
  // The registry holds what each level's file streams: the open world's in-memory removal is not in it until saved.
  TArray<FName> Referencers;
  IAssetRegistry::GetChecked().GetReferencers(FName(*LongPackageName), Referencers,
                                              UE::AssetRegistry::EDependencyCategory::Package);
  for (const FName Referencer : Referencers) {
    const FString PackageName = Referencer.ToString();
    FString MapFilename, Message, Code;
    if (!TryGetAbsoluteMapFilename(PackageName, MapFilename) || !FPaths::FileExists(MapFilename) ||
        !ValidateWritableGameMapPath(PackageName, MapFilename, TEXT("Referencing level"), Message, Code)) {
      continue; // not a level in the project's own content (a Blueprint naming the level, an engine map)
    }
    if (!McpCapabilityPrincipal::ActiveRequestPermitsPath(PackageName)) {
      Out.FailedLevels.Add(PackageName); // outside a restricted caller's paths: neither loaded nor changed
      continue;
    }
    const bool bEditorWorld = IsCurrentEditorWorldPackage(PackageName);
    UPackage* Package = FindPackage(nullptr, *PackageName);
    const bool bWasLoaded = Package != nullptr;
    // Unsaved edits are the user's own: a level dirty before this delete keeps the removal in memory, unsaved.
    const bool bWasDirty = bEditorWorld ? bEditorWorldWasDirty : (Package && Package->IsDirty());
    if (!Package) {
      Package = LoadPackage(nullptr, *PackageName, LOAD_NoWarn | LOAD_Quiet);
    }
    UWorld* World = Package ? UWorld::FindWorldInPackage(Package) : nullptr;
    if (!World) {
      continue;
    }
    TArray<ULevelStreaming*> Streaming = World->GetStreamingLevels();
    bool bRemoved = false;
    for (ULevelStreaming* Level : Streaming) {
      if (McpStreamsLevel(Level, LongPackageName, ObjectPath)) {
        World->RemoveStreamingLevel(Level); // the open world's loaded copy was already taken out of it
        World->MarkPackageDirty();
        bRemoved = true;
      }
    }
    if (!bRemoved) {
      // It names the level some other way (a soft reference in an actor), not as a streaming level: left as it is.
    } else if (bWasDirty) {
      Out.UnsavedLevels.Add(PackageName);
    } else if (McpSafeOperations::McpSafeLevelSave(World->PersistentLevel, PackageName)) {
      Out.CleanedLevels.Add(PackageName);
    } else {
      Out.FailedLevels.Add(PackageName);
    }
    if (!bWasLoaded) {
      // Loaded only to be cleaned: unloaded again, so the delete leaves the editor holding what it held before.
      FText Error;
      UPackageTools::UnloadPackages({Package}, Error, true);
    }
  }
}
} // namespace McpLevelHandlers
