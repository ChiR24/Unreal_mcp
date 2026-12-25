#include "Domains/Level/Copy/McpLevelCopyOperations.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/Guid.h"
#include "Misc/SecureHash.h"
#include "Misc/Paths.h"

namespace McpLevelHandlers {
namespace {
bool PathExists(const FString& Path, bool bDirectory) {
  return bDirectory ? IFileManager::Get().DirectoryExists(*Path)
                    : IFileManager::Get().FileExists(*Path);
}

} // namespace

static bool SameLevelFile(const FString& From, const FString& To) {
  const FMD5Hash Source = FMD5Hash::HashFile(*From);
  return Source.IsValid() && Source == FMD5Hash::HashFile(*To);
}

bool CopyPath(const FString& To, const FString& From, bool bDirectory) {
  IFileManager::Get().MakeDirectory(*FPaths::GetPath(To), true);
  IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
  if (!bDirectory) return PlatformFile.CopyFile(*To, *From) && SameLevelFile(From, To);
  if (!PlatformFile.CopyDirectoryTree(*To, *From, false)) return false;
  TArray<FString> Files;
  IFileManager::Get().FindFilesRecursive(Files, *From, TEXT("*"), true, false);
  for (const FString& File : Files) if (!SameLevelFile(File, To / File.RightChop(From.Len() + 1))) return false;
  return true;
}

bool DeleteLevelPath(const FString& Path, bool bDirectory) {
  return bDirectory ? IFileManager::Get().DeleteDirectory(*Path, false, true)
                    : IFileManager::Get().Delete(*Path, false, true, true);
}

bool BackupForOverwrite(const FString& Path,
                        bool bDirectory,
                        const TCHAR* Label,
                        bool& bExisted,
                        FString& BackupPath,
                        FString& ErrorMessage,
                        FString& ErrorCode) {
  bExisted = PathExists(Path, bDirectory);
  BackupPath.Reset();
  if (!bExisted) {
    return true;
  }
  // A directory backup keeps a package-safe name; a file backup gets a suffix no loader reads.
  const FString Candidate = Path + (bDirectory ? TEXT("_mcp_backup_") : TEXT(".mcp_backup_")) +
                            FGuid::NewGuid().ToString(EGuidFormats::Digits);
  if (!CopyPath(Candidate, Path, bDirectory)) {
    DeleteLevelPath(Candidate, bDirectory);
    ErrorMessage = FString::Printf(TEXT("Failed to back up %s before overwrite: %s"),
                                   Label, *Path);
    ErrorCode = TEXT("DESTINATION_BACKUP_FAILED");
    return false;
  }
  BackupPath = Candidate;
  if (!DeleteLevelPath(Path, bDirectory)) {
    ErrorMessage = FString::Printf(TEXT("Failed to prepare %s for overwrite: %s"),
                                   Label, *Path);
    ErrorCode = TEXT("DESTINATION_DELETE_FAILED");
    return false;
  }
  return true;
}

bool RestoreBackup(const FString& Path, const FString& BackupPath, bool bDirectory) {
  if (BackupPath.IsEmpty()) return true;
  if (!PathExists(BackupPath, bDirectory)) return false;
  if (PathExists(Path, bDirectory) && !DeleteLevelPath(Path, bDirectory)) return false;
  const bool bRestored = CopyPath(Path, BackupPath, bDirectory);
  if (bRestored) {
    DeleteLevelPath(BackupPath, bDirectory);
  }
  return bRestored;
}
} // namespace McpLevelHandlers
