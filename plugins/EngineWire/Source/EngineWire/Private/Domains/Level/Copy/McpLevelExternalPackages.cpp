#include "Domains/Level/Copy/McpLevelCopyOperations.h"
#include "Domains/Level/Lifecycle/McpLevelPathSafety.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/Paths.h"

namespace McpLevelHandlers {
bool GetExternalPackageDirectory(const FString& PackagePath,
                                 const FString& RootDirectoryName,
                                 FString& OutDirectory) {
  if (!IsGameLevelPackagePath(PackagePath)) {
    return false;
  }
  const FString RelativePackagePath = PackagePath.RightChop(6);
  if (RelativePackagePath.IsEmpty()) {
    return false;
  }
  OutDirectory = FPaths::ConvertRelativePathToFull(
      FPaths::ProjectContentDir() / RootDirectoryName / RelativePackagePath);
  FPaths::NormalizeDirectoryName(OutDirectory);
  return IsUnderProjectContentDir(OutDirectory);
}

// Do not move a nested level's external actors, or unrelated files, with this map.
static bool OwnExternalTree(const FString& Directory) {
  TArray<FString> Files;
  IFileManager::Get().FindFilesRecursive(Files, *Directory, TEXT("*"), true, false);
  for (const FString& File : Files) {
    TArray<FString> Parts;
    File.RightChop(Directory.Len() + 1).ParseIntoArray(Parts, TEXT("/"));
    if (Parts.Num() != 3 || !File.EndsWith(TEXT(".uasset"))) return false;
  }
  return true;
}

bool BuildExternalPackageDirectoryCopyPlan(
    const FString& SourcePackagePath,
    const FString& DestinationPackagePath,
    const FString& RootDirectoryName,
    bool bOverwrite,
    FExternalPackageDirectoryCopyPlan& Plan,
    FString& ErrorMessage,
    FString& ErrorCode) {
  if (!GetExternalPackageDirectory(SourcePackagePath, RootDirectoryName,
                                   Plan.SourceDirectory) ||
      !GetExternalPackageDirectory(DestinationPackagePath, RootDirectoryName,
                                   Plan.DestinationDirectory)) {
    return true;
  }

  if (Plan.SourceDirectory.Equals(Plan.DestinationDirectory, ESearchCase::IgnoreCase) ||
      Plan.SourceDirectory.StartsWith(Plan.DestinationDirectory + TEXT("/")) ||
      Plan.DestinationDirectory.StartsWith(Plan.SourceDirectory + TEXT("/"))) {
    ErrorCode = TEXT("OVERLAPPING_LEVELS");
    ErrorMessage = TEXT("The external package directories overlap; choose independent level paths.");
    return false;
  }
  IFileManager& FileManager = IFileManager::Get();
  Plan.bSourceExists = FileManager.DirectoryExists(*Plan.SourceDirectory);
  Plan.bDestinationExists = FileManager.DirectoryExists(*Plan.DestinationDirectory);

  if ((Plan.bSourceExists && !OwnExternalTree(Plan.SourceDirectory)) ||
      (Plan.bDestinationExists && !OwnExternalTree(Plan.DestinationDirectory))) {
    ErrorCode = TEXT("UNOWNED_EXTERNAL_FILES");
    ErrorMessage = TEXT("External package folders contain nested levels or unrelated files. Nothing was copied.");
    return false;
  }
  if (Plan.bDestinationExists && !bOverwrite) {
    ErrorMessage = FString::Printf(
        TEXT("Destination external package directory already exists: %s"),
        *Plan.DestinationDirectory);
    ErrorCode = TEXT("DESTINATION_EXISTS");
    return false;
  }
  return true;
}

bool DeleteExternalPackageDirectory(const FString& PackagePath,
                                    const FString& RootDirectoryName,
                                    bool& bSourceExists,
                                    bool& bDeleted,
                                    FString& ErrorMessage,
                                    FString& ErrorCode) {
  FString Directory;
  if (!GetExternalPackageDirectory(PackagePath, RootDirectoryName, Directory)) {
    bSourceExists = false;
    bDeleted = false;
    return true;
  }

  IFileManager& FileManager = IFileManager::Get();
  bSourceExists = FileManager.DirectoryExists(*Directory);
  if (!bSourceExists) {
    bDeleted = false;
    return true;
  }

  bDeleted = OwnExternalTree(Directory) && FileManager.DeleteDirectory(*Directory, false, true);
  if (!bDeleted) {
    ErrorMessage = FString::Printf(
        TEXT("Failed to delete source external package directory: %s"),
        *Directory);
    ErrorCode = TEXT("SOURCE_EXTERNAL_DELETE_FAILED");
    return false;
  }
  return true;
}
} // namespace McpLevelHandlers
