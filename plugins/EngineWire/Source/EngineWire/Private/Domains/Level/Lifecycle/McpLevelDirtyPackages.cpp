#include "Domains/Level/Lifecycle/McpLevelDirtyPackageLoad.h"

#include "Core/Journal/McpChangeJournal.h"
#include "Foundation/McpCapabilityPrincipal.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "FileHelpers.h"
#include "RenderingThread.h"

#include "Safety/McpSafeOperationsAssetSave.h"
#include "Safety/McpSafeOperationsLevelSave.h"

namespace McpLevelHandlers {
TArray<UPackage*> AddBlockingDirtyPackages(const TSharedPtr<FJsonObject>& Result) {
  int32 WorldCount = 0;
  // Only those the caller is told of: a caller held to paths is told of no other team's unsaved work, nor how much.
  const TArray<UPackage*> Packages = McpSafeOperations::McpToldBlockingDirtyPackages(WorldCount);
  TArray<TSharedPtr<FJsonValue>> Names;
  for (int32 Index = 0; Index < Packages.Num() && Index < 100; ++Index) {
    Names.Add(MakeShared<FJsonValueString>(Packages[Index]->GetName()));
  }
  Result->SetArrayField(TEXT("unsavedPackages"), Names);
  Result->SetNumberField(TEXT("unsavedPackageCount"), Packages.Num());
  // Whose change each one holds: two apps sharing the editor could not tell their own unsaved work from the other's.
  Result->SetArrayField(TEXT("unsavedBy"), McpChangeJournal::UnsavedBy(Packages, 100));
  return Packages;
}

FString FirstPackageName(const TArray<UPackage*>& Packages) {
  return Packages.Num() > 0 ? Packages[0]->GetName() : FString(TEXT("none"));
}

void AddUnsavedState(const TSharedPtr<FJsonObject>& Result, const ULevel* Level) {
  // "Is the level saved?" had no read answer; restart_editor validateOnly was the only one.
  const TArray<UPackage*> Packages = AddBlockingDirtyPackages(Result);
  // A level outside a held caller's paths (another team's, made current) is not told of: whether it is saved is theirs.
  if (Level && !McpCapabilityPrincipal::ActiveRequestPermitsObject(Level)) {
    return;
  }
  // A one-file-per-actor (World Partition) level keeps its actors in external packages:
  // moving one dirties that package, not the level's.
  bool bUnsaved = Level && Level->GetOutermost()->IsDirty();
  if (Level && !bUnsaved) {
    for (UPackage* External : Level->GetLoadedExternalObjectPackages()) {
      if (External && External->IsDirty() && Packages.Contains(External)) {
        bUnsaved = true;
        break;
      }
    }
  }
  Result->SetBoolField(TEXT("unsaved"), bUnsaved);
}

bool SaveBlockingDirtyPackagesForLevelLoad(int32& OutInitialWorldPackages,
                                           int32& OutInitialContentPackages,
                                           int32& OutRemainingWorldPackages,
                                           int32& OutRemainingContentPackages,
                                           int32& OutFailedPackages,
                                           TArray<FString>* OutFailedNames) {
  OutFailedPackages = 0;
  // A caller held to paths saves only its own (McpSafeLevelSave and McpSafeAssetSave refuse the rest), so what it is
  // not told of is neither saved, counted nor named, and does not fail its save: a load is refused over another team's
  // unsaved level by McpRefuseLoadOverUnsavedLevels, which no count of theirs reaches.
  const TArray<UPackage*> Packages = McpSafeOperations::McpToldBlockingDirtyPackages(OutInitialWorldPackages);
  OutInitialContentPackages = Packages.Num() - OutInitialWorldPackages;
  for (UPackage* Package : Packages) {
    UWorld* PackageWorld = UWorld::FindWorldInPackage(Package);
    const bool bSaved = PackageWorld && PackageWorld->PersistentLevel
        ? McpSafeOperations::McpSafeLevelSave(PackageWorld->PersistentLevel, Package->GetName())
        : McpSafeOperations::McpSafeAssetSave(Package);
    OutFailedPackages += bSaved ? 0 : 1;
    if (!bSaved && OutFailedNames)
      OutFailedNames->Add(Package->GetName());
  }

  FlushRenderingCommands();
  McpSafeOperations::McpCountBlockingDirtyPackages(OutRemainingWorldPackages, OutRemainingContentPackages);
  return OutFailedPackages == 0 && OutRemainingWorldPackages + OutRemainingContentPackages == 0;
}
} // namespace McpLevelHandlers
