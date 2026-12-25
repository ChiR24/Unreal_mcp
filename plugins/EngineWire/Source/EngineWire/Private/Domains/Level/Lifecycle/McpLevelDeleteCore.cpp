#include "Domains/Level/McpLevelActions.h"
#include "Domains/Level/Lifecycle/McpLevelDeletion.h"
#include "Domains/Level/Copy/McpLevelCopyOperations.h"
#include "Domains/Level/Lifecycle/McpLevelPathSafety.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetReferencers.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Foundation/McpCapabilityPrincipal.h"

#include "Engine/World.h"
#include "Engine/LevelStreaming.h"
#include "EngineWireLog.h"
#include "HAL/FileManager.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"

namespace McpLevelHandlers {
// The whole delete of one level, for manage_level delete and for a bulk delete that meets a level: its streaming level
// out of the open world, its package unloaded (which releases what holds a loaded level, such as a landscape's info),
// its files gone, then the saved levels that streamed it cleaned. A level that is open is never deleted, nor, for a
// caller held to paths, one that content outside them still uses (another team's level that streams it): that content
// would break, and the caller may not change it.
void McpDeleteLevelPackage(const FString& LongPackageName, FMcpLevelDeleteOutcome& Out) {
  if (McpCapabilityPrincipal::ActiveRequestIsPathRestricted() &&
      McpUsedOutsideCaller(McpOutsideReferencers(LongPackageName, {LongPackageName}))) {
    Out.bUsedOutsideCaller = true;
    return;
  }
  const FString ObjectPath = McpToObjectPath(LongPackageName);
  FLevelFileDeletion& Deletion = Out.Files;
  DeleteLevelFiles(LongPackageName, false, Deletion);
  ScanLevelPackagePath(LongPackageName, Deletion.MapFilename);

  bool& bCurrentWorldMatchesTarget = Out.bCurrentWorldMatchesTarget;
  UWorld* OpenWorld = McpHandlerUtils::GetEditorWorld();
  const bool bEditorWorldWasDirty = OpenWorld && OpenWorld->GetOutermost()->IsDirty();
  // Never evict a live streaming entry to make an on-disk delete possible.
  bCurrentWorldMatchesTarget = IsCurrentEditorWorldPackage(LongPackageName);
  if (OpenWorld) {
    for (ULevelStreaming* Stream : OpenWorld->GetStreamingLevels()) {
      if (Stream && Stream->GetWorldAssetPackageName().Equals(LongPackageName, ESearchCase::IgnoreCase)) {
        Out.bPackageStillLoaded = true;
        return;
      }
    }
  }
  UPackage* LoadedPackage = FindPackage(nullptr, *LongPackageName);
  Out.bWasLoaded = LoadedPackage != nullptr;
  if (LoadedPackage && LoadedPackage->IsDirty()) { Out.bPackageStillLoaded = true; return; }
  bool bPackageUnloadAttempted = false;
  bool bPackageUnloadSucceeded = false;
  TryUnloadLoadedLevelPackageForDelete(LongPackageName, bCurrentWorldMatchesTarget,
                                       LoadedPackage, bPackageUnloadAttempted,
                                       bPackageUnloadSucceeded);
  const bool bPackageStillLoaded = Out.bPackageStillLoaded = LoadedPackage != nullptr;
  const bool bPackageExisted = FPackageName::DoesPackageExist(LongPackageName);

  if (!bCurrentWorldMatchesTarget && !bPackageStillLoaded) {
    UE_LOG(LogEngineWireSubsystem, Log,
           TEXT("delete_level: Deleting level files directly after registry/editor cleanup: %s"),
           *Deletion.MapFilename);
    DeleteLevelFiles(LongPackageName, true, Deletion);
  }

  ScanLevelPackagePath(LongPackageName, Deletion.MapFilename);

  const bool bMapFileStillExists = !Deletion.MapFilename.IsEmpty() &&
                                   IFileManager::Get().FileExists(*Deletion.MapFilename);
  // A level that is nowhere (on disk, in the registry, in memory) stays a success, as a cleanup may repeat, and says
  // nothing was deleted.
  const bool bNowhere = Out.bNowhere = !Deletion.bMapExisted && !bPackageExisted && !bPackageStillLoaded;
  const bool bDeleted = Out.bDeleted = (Deletion.bDeletedMap && !bMapFileStillExists) || bNowhere;
  // Only once the level is gone: a delete that failed leaves the levels that stream it as they were.
  if (bDeleted && !bNowhere) {
    RemoveSavedStreamingReferences(LongPackageName, ObjectPath, bEditorWorldWasDirty, Out.References);
  }
}
} // namespace McpLevelHandlers
