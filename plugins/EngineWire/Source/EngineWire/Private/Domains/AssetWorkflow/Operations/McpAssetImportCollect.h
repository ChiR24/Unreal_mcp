#pragma once

// The import itself, for manage_asset import: one file through an import task, and what it made.

#include "AssetImportTask.h"
#include "Domains/AssetWorkflow/Operations/McpAssetFbxImportOptions.h"
#include "Domains/AssetWorkflow/Operations/McpImportIntoFolder.h"
#include "HAL/IConsoleManager.h"
#include "Safety/McpMissingReferences.h"

// While one of these lives, an import does not sync the Content Browser to what it made. An automated import task asks
// for no sync (AssetTools sets bSyncToBrowser false for it), but where the Interchange editor module declares
// Interchange.FeatureFlags.Import.SyncToBrowser (on by default) AssetTools takes that switch over the caller's choice and
// syncs anyway, which opens the Content Browser drawer. A tool call has no business moving the user's browser, and the
// drawer's open animation holds Slate in responsive mode until a painted frame ends it: an editor that never paints
// (-nullrhi) keeps it for good, and while it is held the editor ticks no Play world, so every later play test stands
// still. The switch is the engine's own and is set back to what it was; where it does not exist, the caller's choice
// already holds.
struct FMcpNoBrowserSync {
  // Set at the priority the switch was last set with, so that whoever set it (an ini, the console) is not outranked.
  FMcpNoBrowserSync()
      : Switch(IConsoleManager::Get().FindConsoleVariable(TEXT("Interchange.FeatureFlags.Import.SyncToBrowser"))),
        bWas(Switch && Switch->GetBool()) {
    if (bWas) {
      Switch->Set(false, By());
    }
  }
  ~FMcpNoBrowserSync() {
    if (bWas) {
      Switch->Set(true, By());
    }
  }
  EConsoleVariableFlags By() const { return static_cast<EConsoleVariableFlags>(Switch->GetFlags() & ECVF_SetByMask); }
  IConsoleVariable *Switch;
  bool bWas;
};

// Imported as DestName itself (the task's destination name), not under the source file's name and renamed after: an
// asset beside it that merely has the file's name is then no target of the importer's.
inline TArray<UObject *> McpImportAndCollect(IAssetTools &AssetTools, UAutomatedAssetImportData *ImportData,
                                             const FString &DestPath, const FString &DestName) {
  const FMcpNoMessageLogWindow NoLogWindow;
  const FMcpNoBrowserSync NoBrowserSync;
  const TSet<FString> Before = McpAssetPathsIn(DestPath);
  UAssetImportTask *Task = NewObject<UAssetImportTask>();
  Task->Filename = ImportData->Filenames.Num() > 0 ? ImportData->Filenames[0] : FString();
  Task->DestinationPath = DestPath;
  Task->DestinationName = DestName;
  Task->bReplaceExisting = ImportData->bReplaceExisting;
  Task->bAutomated = true;
  Task->bSave = false;
  Task->Factory = ImportData->Factory;
  // Everything the file makes lands in DestPath itself, not in folders an Interchange pipeline adds below it.
  const FMcpImportIntoFolder IntoFolder(*Task);
  AssetTools.ImportAssetTasks({Task});
  TArray<UObject *> Imported;
  for (const FString &Path : Task->ImportedObjectPaths) {
    if (UObject *Object = FSoftObjectPath(Path).TryLoad()) {
      Imported.AddUnique(Object);
    }
  }
  if (ImportData->Factory != nullptr) {
    McpAddFolderNewcomers(DestPath, Before, Imported);
  }
  return Imported;
}

// Saves the primary asset (reloaded under its final name) and everything imported beside it: true when all were
// written. What they refer to is judged once all are saved: the mesh saved first refers to a material still unsaved.
inline bool McpSaveImports(UObject *Reloaded, const UObject *Primary, const TArray<UObject *> &Imported) {
  const FMcpCheckReferencesAfterSaves CheckOnceAllSaved;
  bool bSaved = Reloaded && McpSafeAssetSave(Reloaded);
  for (UObject *Other : Imported) {
    if (Other && Other != Primary && !McpSafeAssetSave(Other)) {
      bSaved = false;
    }
  }
  return bSaved;
}
