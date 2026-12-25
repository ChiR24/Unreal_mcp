// Copyright (c) 2025 EngineWire Contributors
//
// The files of a project C++ class, for remove_cpp_class and edit_cpp_class: <Name>.h and <Name>.cpp under a project
// module's source folder (as create_cpp_class names them), the class given as MyActor, AMyActor or
// /Script/<Module>.MyActor. Only the project's own Source is searched, never engine or plugin classes.

#include "Domains/SystemControl/McpSystemPrivate.h"

#include "Dom/JsonObject.h"
#include "GameProjectUtils.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"

namespace McpSystemControlHandlers {
namespace {
void ClassFiles(const FModuleContextInfo& Module, const FString& Name, TArray<FString>& OutHeaders, TArray<FString>& OutCpps) {
  IFileManager::Get().FindFilesRecursive(OutHeaders, *Module.ModuleSourcePath, *(Name + TEXT(".h")), true, false);
  IFileManager::Get().FindFilesRecursive(OutCpps, *Module.ModuleSourcePath, *(Name + TEXT(".cpp")), true, false);
  for (FString& File : OutHeaders) File = FPaths::ConvertRelativePathToFull(File);
  for (FString& File : OutCpps) File = FPaths::ConvertRelativePathToFull(File);
}
} // namespace

bool McpFindClassFiles(const TSharedPtr<FJsonObject>& Payload, FMcpClassFiles& Out, FString& OutError, FString& OutCode) {
  FString Name, ModuleName;
  Payload->TryGetStringField(TEXT("className"), Name);
  Payload->TryGetStringField(TEXT("moduleName"), ModuleName);
  // /Script/<Module>.<Name> names both.
  FString PathModule, PathName;
  if (Name.StartsWith(TEXT("/Script/")) && Name.Mid(8).Split(TEXT("."), &PathModule, &PathName)) {
    if (!ModuleName.IsEmpty() && !ModuleName.Equals(PathModule, ESearchCase::IgnoreCase)) {
      OutError = TEXT("moduleName conflicts with the module named by className.");
      OutCode = TEXT("INVALID_ARGUMENT");
      return false;
    }
    ModuleName = PathModule;
    Name = PathName;
  }
  if (!McpIsCppIdentifier(Name)) {
    OutError = FString::Printf(TEXT("className '%s' is not a C++ class name (MyActor, AMyActor or /Script/<Module>.MyActor)."), *Name);
    OutCode = TEXT("INVALID_ARGUMENT");
    return false;
  }
  TArray<FModuleContextInfo> Modules;
  if (!ModuleName.IsEmpty()) {
    const FModuleContextInfo* Found = McpFindProjectModule(ModuleName);
    if (!Found) {
      OutError = FString::Printf(TEXT("The project has no module '%s'. Its modules: %s."), *ModuleName, *McpProjectModuleNames());
      OutCode = TEXT("MODULE_NOT_FOUND");
      return false;
    }
    Modules.Add(*Found);
  } else {
    Modules = GameProjectUtils::GetCurrentProjectModules();
  }
  // Its files are named without the prefix (AMyActor lives in MyActor.h): try the name as given, then without one.
  TArray<FString> Candidates = {Name};
  if (Name.Len() > 2 && FChar::IsUpper(Name[0]) && FChar::IsUpper(Name[1]) && FString(TEXT("AUFIES")).Contains(Name.Left(1))) {
    Candidates.Add(Name.Mid(1));
  }
  bool bFound = false;
  for (const FString& Candidate : Candidates) {
    for (const FModuleContextInfo& Each : Modules) {
      TArray<FString> Headers, Cpps;
      ClassFiles(Each, Candidate, Headers, Cpps);
      if (Headers.Num() + Cpps.Num() == 0) continue;
      if (bFound) {
        OutError = FString::Printf(TEXT("Modules %s and %s both have files named %s: name the module with moduleName."),
                                   *Out.ModuleName, *Each.ModuleName, *Candidate);
        OutCode = TEXT("AMBIGUOUS_CLASS");
        return false;
      }
      bFound = true;
      Out.ModuleName = Each.ModuleName;
      Out.BaseName = Candidate;
      Out.Headers = Headers;
      Out.Cpps = Cpps;
    }
    if (bFound) break;
  }
  if (!bFound) {
    OutError = FString::Printf(TEXT("No project module (%s) has a file named %s.h or .cpp. Only classes in the project's own "
                                    "Source are reached here, not engine or plugin classes."),
                               *McpProjectModuleNames(), *FString::Join(Candidates, TEXT(".h or .cpp, or ")));
    OutCode = TEXT("CLASS_NOT_FOUND");
    return false;
  }
  return true;
}
} // namespace McpSystemControlHandlers
