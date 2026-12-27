#pragma once

// The import itself, for manage_asset import: one file through an import task, and what it made.

#include "AssetImportTask.h"
#include "Domains/AssetWorkflow/Operations/McpAssetFbxImportOptions.h"
#include "Domains/AssetWorkflow/Operations/McpImportIntoFolder.h"
#include "Domains/AssetWorkflow/Optimization/McpAssetMeshCollision.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsResponses.h"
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
// asset beside it that merely has the file's name is then no target of the importer's. Nanite is the call's (1, 0, or
// INDEX_NONE for none given), and so is MaterialPrefix (McpImportIntoFolder.h). A mesh written over gets the collision it had back where
// the file brings none, but with bSetsCollision, whose caller sets that of what came in. OutClashes names each asset of the file whose
// place was taken, OutNoMaterial each of its materials the project has none for.
inline TArray<UObject *> McpImportAndCollect(IAssetTools &AssetTools, UAutomatedAssetImportData *ImportData,
                                             const FString &DestPath, const FString &DestName, int32 Nanite,
                                             const FString &MaterialPrefix, const FMcpImportRig &Rig, TArray<FMcpImportClash> &OutClashes,
                                             TArray<FString> &OutNoMaterial, bool bSetsCollision) {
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
  const FMcpImportIntoFolder IntoFolder(*Task, Nanite, MaterialPrefix, Rig);
  UObject *const There = Task->bReplaceExisting
      ? LoadObject<UObject>(nullptr, *FString::Printf(TEXT("%s/%s.%s"), *DestPath, *DestName, *DestName), nullptr, LOAD_NoWarn | LOAD_Quiet)
      : nullptr;
  McpMendImportNotes(There);
  {
    McpMeshCollision::FBeforeImport Shapes(There);
    AssetTools.ImportAssetTasks({Task});
    if (bSetsCollision) Shapes.LeaveTo(Task->ImportedObjectPaths);
  }
  OutClashes = IntoFolder.Clashes();
  OutNoMaterial = IntoFolder.NoMaterial();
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

// The packages of what an import returned, by long package name.
inline TSet<FString> McpPackagesOf(const TArray<UObject *> &Objects) {
  TSet<FString> Packages;
  for (const UObject *Object : Objects) {
    if (Object) Packages.Add(Object->GetOutermost()->GetName());
  }
  return Packages;
}

// One warning per asset of the file whose place was taken: what became of it, and what became of what was there. The
// names pipeline plans names before anything is made: each is judged by what the import made (MadePackages, the
// packages of what it returned, before the call renamed the asset its reply is about from PrimaryWas to PrimaryIs). An
// asset planned under a free name that the importer did not make (its image file missing) is said not imported, and a
// taken place this import itself wrote (another of the file's assets named alike, or sent back over its earlier copy)
// is not said unchanged.
inline void McpAppendClashWarnings(const TArray<FMcpImportClash> &Clashes, const TSet<FString> &MadePackages,
                                   const FString &PrimaryWas, const FString &PrimaryIs, const TSharedPtr<FJsonObject> &Resp) {
  TArray<FString> Reused; // as a rule all of a file's materials, on its second import: how it is meant, so no warning
  for (const FMcpImportClash &Each : Clashes) {
    if (Each.bReused) {
      Reused.Add(FPackageName::GetShortName(Each.Taken));
      continue;
    }
    if (Each.bNormals) {
      McpHandlerUtils::AppendWarning(Resp, FString::Printf(TEXT("%s was set to compute its own normals, so it would not have been shaded as in the file: it uses the file's normals now. manage_geometry configure_mesh_lods (lodOp set_settings, lodIndex 0, recomputeNormals true) sets it back."), *Each.Taken));
      continue;
    }
    const FString Made = !PrimaryIs.IsEmpty() && Each.Made == PrimaryWas ? PrimaryIs : Each.Made;
    const bool bMade = !Each.Made.IsEmpty() && MadePackages.Contains(Each.Made);
    const FString Held = MadePackages.Contains(Each.Taken)
        ? FString::Printf(TEXT("%s holds another of the file's assets, which this import put there"), *Each.Taken)
        : FString::Printf(TEXT("%s is already there and was left as it was"), *Each.Taken);
    McpHandlerUtils::AppendWarning(Resp, Each.Made.IsEmpty()
        ? FString::Printf(TEXT("The file's %s %s was not imported: %s, and a thousand names beside it are taken."), *Each.Kind, *Each.Name, *Held)
        : Each.bEarlier && bMade
        ? FString::Printf(TEXT("The file's %s %s replaced %s, which an earlier import of this same file made for it."), *Each.Kind, *Each.Name, *Made)
        : Each.bEarlier
        ? FString::Printf(TEXT("The file's %s %s was not imported: the importer made nothing over %s, which an earlier import of this same file made for it and which was left as it was."), *Each.Kind, *Each.Name, *Made)
        : bMade
        ? FString::Printf(TEXT("The file's %s %s was imported as %s: %s."), *Each.Kind, *Each.Name, *Made, *Held)
        : FString::Printf(TEXT("The file's %s %s was not imported: %s, and the importer made nothing at %s instead."), *Each.Kind, *Each.Name, *Held, *Made));
  }
  if (Reused.Num() > 0) {
    Resp->SetArrayField(TEXT("reusedMaterials"), McpHandlerUtils::ToJsonStringArray(Reused));
  }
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
