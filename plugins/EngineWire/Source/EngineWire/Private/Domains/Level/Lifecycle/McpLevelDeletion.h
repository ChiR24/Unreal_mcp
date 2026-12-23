#pragma once

#include "CoreMinimal.h"

class UPackage;

namespace McpLevelHandlers {
int32 RemoveStreamingReferencesForLevelDelete(const FString& LongPackageName, const FString& ObjectPath, bool& bCurrentWorldMatchesTarget);
void TryUnloadLoadedLevelPackageForDelete(const FString& LongPackageName, bool bCurrentWorldMatchesTarget, UPackage*& LoadedPackage, bool& bPackageUnloadAttempted, bool& bPackageUnloadSucceeded);

// What DeleteLevelFiles found on disk and removed.
struct FLevelFileDeletion {
  FString MapFilename;
  bool bMapExisted = false;
  bool bDeletedMap = false;
  bool bBuiltDataExists = false;
  bool bDeletedBuiltData = false;
  bool bSidecarDeleteAttempted = false;
  bool bExternalActorsExists = false;
  bool bDeletedExternalActors = false;
  bool bExternalObjectsExists = false;
  bool bDeletedExternalObjects = false;
  // The first external-directory refusal; empty when none failed.
  FString SidecarErrorMessage;
  FString SidecarErrorCode;

  bool SidecarsRemoved() const {
    return SidecarErrorMessage.IsEmpty() && (!bBuiltDataExists || bDeletedBuiltData) &&
           (!bExternalActorsExists || bDeletedExternalActors) &&
           (!bExternalObjectsExists || bDeletedExternalObjects);
  }
};

// The saved levels whose files streamed a deleted level: cleaned (the streaming level removed and the level saved),
// unsaved (dirty with edits of the user's before the delete, so the removal stays in memory for them to save), or
// failed (the save failed).
struct FMcpStreamingReferenceCleanup {
  TArray<FString> CleanedLevels;
  TArray<FString> UnsavedLevels;
  TArray<FString> FailedLevels;
};

// Removes LongPackageName's streaming level from every project level whose saved file streams it (from the asset
// registry), loading a level that is not loaded and unloading it again, and saves each one that was not dirty already.
void RemoveSavedStreamingReferences(const FString& LongPackageName, const FString& ObjectPath, bool bEditorWorldWasDirty,
                                    FMcpStreamingReferenceCleanup& Out);

// What McpDeleteLevelPackage did to one level.
struct FMcpLevelDeleteOutcome {
  FLevelFileDeletion Files;
  FMcpStreamingReferenceCleanup References;
  bool bCurrentWorldMatchesTarget = false;
  bool bWasLoaded = false;
  bool bPackageStillLoaded = false;
  bool bNowhere = false; // on disk, in the registry and in memory, the level was nowhere
  bool bDeleted = false; // its map file is gone (or it was nowhere)
  bool bUsedOutsideCaller = false; // content outside a held caller's paths uses the level: nothing was deleted
  int32 RemovedStreamingRefs = 0;
};

// Deletes the level LongPackageName (a valid, writable game map path): see McpLevelDeleteCore.cpp.
void McpDeleteLevelPackage(const FString& LongPackageName, FMcpLevelDeleteOutcome& Out);

// Finds PackagePath's map file and _BuiltData package; with bDelete, removes them and, once the map
// file is gone, its __ExternalActors__/__ExternalObjects__ directories.
void DeleteLevelFiles(const FString& PackagePath, bool bDelete, FLevelFileDeletion& Out);
} // namespace McpLevelHandlers
