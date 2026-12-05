// Copyright (c) 2025 EngineWire Contributors

#include "Domains/AssetWorkflow/Analysis/McpAssetConfigRefs.h"

#include "Foundation/BridgeHelpers/Security/McpProjectPaths.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"

namespace
{
// What ends a package name in config text: a character no package name holds ('.' starts the object name, ':' a
// subobject, a quote or a comma closes the value) and the brackets, '=' and ';' that config syntax puts around one.
const TCHAR *const ReportConfigPathEnd = TEXT("\\:*?\"<>|' ,.&!~\r\n\t@#()[]{};=");

} // namespace

TMap<FString, TArray<FString>> McpConfigNamedPackages() {
  TMap<FString, TArray<FString>> Named; // FString keys compare without case, as package names do
  const FString Project = McpProjectRootDir();
  for (const TCHAR *Root : {TEXT("Config"), TEXT("Saved/Config")}) {
    TArray<FString> Subfolders;
    IFileManager::Get().FindFiles(Subfolders, *(Project / Root / TEXT("*")), false, true);
    Subfolders.Sort();
    TArray<FString> Folders;
    Folders.Add(FString(Root));
    for (const FString &Subfolder : Subfolders) {
      Folders.Add(FString(Root) / Subfolder);
    }
    for (const FString &Folder : Folders) {
      TArray<FString> Inis;
      IFileManager::Get().FindFiles(Inis, *(Project / Folder / TEXT("*.ini")), true, false);
      Inis.Sort();
      for (const FString &Ini : Inis) {
        const FString Relative = Folder / Ini;
        FString File, PathError, Text;
        // The shared resolver keeps the read inside the project, with no link on the way.
        if (!McpResolveProjectFilePath(Relative, File, PathError) || !FFileHelper::LoadFileToString(Text, *File)) {
          continue;
        }
        for (int32 At = Text.Find(TEXT("/Game/")); At != INDEX_NONE;) {
          int32 End = At + 6;
          while (End < Text.Len() && !FCString::Strchr(ReportConfigPathEnd, Text[End])) {
            ++End;
          }
          Named.FindOrAdd(Text.Mid(At, End - At)).AddUnique(Relative);
          At = Text.Find(TEXT("/Game/"), ESearchCase::IgnoreCase, ESearchDir::FromStart, End);
        }
      }
    }
  }
  return Named;
}
