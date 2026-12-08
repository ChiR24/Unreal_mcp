// Copyright (c) 2025 EngineWire Contributors
//
// list_cpp_classes: the project's own C++ code. Its modules, the classes, structs and enums each loaded module
// declares (from reflection: the header is the ModuleRelativePath UHT records, so a header that declares several types
// names each of them), and every C++ source file under the project's Source folder. Paths are project-relative, as
// read_cpp_class takes them. Engine and plugin code is never listed, nor a file reached through a symbolic link.

#include "Domains/SystemControl/CppSource/McpCppSource.h"
#include "Domains/SystemControl/McpSystemPrivate.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPaths.h"
#include "Foundation/McpCapabilityPrincipal.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "EngineWireSubsystem.h"
#include "GameProjectUtils.h"
#include "HAL/FileManager.h"
#include "Misc/App.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "UObject/Class.h"
#include "UObject/Package.h"
#include "UObject/UObjectHash.h"

namespace McpCppSource {
FString SourceDir() {
  FString Dir = FPaths::ConvertRelativePathToFull(FPaths::GameSourceDir());
  FPaths::NormalizeDirectoryName(Dir);
  return Dir + TEXT("/");
}

FString ProjectRelative(const FString& FullPath) {
  FString Relative = FullPath;
  FPaths::MakePathRelativeTo(Relative, *FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()));
  return Relative;
}

FString KindOf(const FString& Path) {
  const FString Extension = FPaths::GetExtension(Path).ToLower();
  static const TCHAR* const Headers[] = {TEXT("h"), TEXT("hpp"), TEXT("hh"), TEXT("hxx"), TEXT("inl")};
  static const TCHAR* const Sources[] = {TEXT("cpp"), TEXT("cc"), TEXT("cxx"), TEXT("c"), TEXT("ispc")};
  for (const TCHAR* Each : Headers) if (Extension == Each) return TEXT("header");
  for (const TCHAR* Each : Sources) if (Extension == Each) return TEXT("source");
  return Extension == TEXT("cs") ? TEXT("rules") : FString();
}

const FModuleContextInfo* ModuleOf(const FString& FullPath) {
  const FModuleContextInfo* Best = nullptr;
  int32 BestLength = 0;
  for (const FModuleContextInfo& Module : GameProjectUtils::GetCurrentProjectModules()) {
    FString Folder = FPaths::ConvertRelativePathToFull(Module.ModuleSourcePath);
    FPaths::NormalizeDirectoryName(Folder);
    if (FPaths::IsUnderDirectory(FullPath, Folder) && Folder.Len() > BestLength) {
      Best = &Module;
      BestLength = Folder.Len();
    }
  }
  return Best;
}
FString LinkOnTheWay(const FString& FullPath) {
  const FString Root = SourceDir().LeftChop(1);
  FString Path = FullPath, Found;
  FPaths::NormalizeFilename(Path);
  // From the file up to the Source folder, which is checked too: a linked Source folder leads out of the project as
  // surely as a link below it.
  while (Path.Len() >= Root.Len()) {
    if (McpIsLinkOnDisk(Path)) Found = Path;
    if (FPaths::IsSamePath(Path, Root)) break;
    Path = FPaths::GetPath(Path);
  }
  return Found;
}

FString LinkRefusal(const FString& FullPath) {
  const FString Link = LinkOnTheWay(FullPath);
  if (Link.IsEmpty()) return FString();
  return FPaths::IsSamePath(Link, FullPath)
             ? FString::Printf(TEXT("%s is a symbolic link, which can lead out of the project: it is not read."), *ProjectRelative(FullPath))
             : FString::Printf(TEXT("%s is reached through the symbolic link %s, which can lead out of the project: it is not read."),
                               *ProjectRelative(FullPath), *ProjectRelative(Link));
}

FString PathRestrictedRefusal() {
  return McpCapabilityPrincipal::ActiveRequestIsPathRestricted()
             ? TEXT("The project's C++ source lies in its Source folder, under none of the caller's allowed paths. Nothing was read.")
             : FString();
}
} // namespace McpCppSource

namespace McpSystemControlHandlers {
namespace {
// A loaded project type's row: its name as C++ spells it, what it is, what it derives from, and its files.
TSharedPtr<FJsonObject> CppTypeRow(UObject* Object, const FModuleContextInfo& Module, const TMap<FString, TArray<FString>>& CppsByName) {
  FString Name, Kind, Parent, Header;
  if (const UClass* Class = Cast<UClass>(Object)) {
    if (Class->HasAnyClassFlags(CLASS_NewerVersionExists)) return nullptr;
    Name = FString(Class->GetPrefixCPP()) + Class->GetName();
    Kind = Class->HasAnyClassFlags(CLASS_Interface) ? TEXT("interface") : TEXT("class");
    if (const UClass* Super = Class->GetSuperClass()) Parent = FString(Super->GetPrefixCPP()) + Super->GetName();
    Header = Class->GetMetaData(TEXT("ModuleRelativePath"));
  } else if (const UScriptStruct* Struct = Cast<UScriptStruct>(Object)) {
    Name = FString(Struct->GetPrefixCPP()) + Struct->GetName();
    Kind = TEXT("struct");
    if (const UStruct* Super = Struct->GetSuperStruct()) Parent = FString(Super->GetPrefixCPP()) + Super->GetName();
    Header = Struct->GetMetaData(TEXT("ModuleRelativePath"));
  } else if (const UEnum* Enum = Cast<UEnum>(Object)) {
    Name = Enum->GetName();
    Kind = TEXT("enum");
    Header = Enum->GetMetaData(TEXT("ModuleRelativePath"));
  } else {
    return nullptr;
  }
  // Hot reload and Live Coding keep the classes they replaced under these prefixes.
  for (const TCHAR* Stale : {TEXT("HOTRELOADED_"), TEXT("LIVECODING_"), TEXT("REINST_")}) {
    if (Object->GetName().StartsWith(Stale)) return nullptr;
  }
  TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
  Row->SetStringField(TEXT("name"), Name);
  Row->SetStringField(TEXT("kind"), Kind);
  Row->SetStringField(TEXT("module"), Module.ModuleName);
  if (!Parent.IsEmpty()) Row->SetStringField(TEXT("parent"), Parent);
  if (!Header.IsEmpty()) {
    const FString HeaderPath = FPaths::ConvertRelativePathToFull(Module.ModuleSourcePath / Header);
    Row->SetStringField(TEXT("header"), McpCppSource::ProjectRelative(HeaderPath));
    const TArray<FString>* Cpps = CppsByName.Find(Module.ModuleName + TEXT("/") + FPaths::GetBaseFilename(Header));
    if (Cpps && Cpps->Num() == 1) Row->SetStringField(TEXT("source"), (*Cpps)[0]);
  }
  return Row;
}
} // namespace

bool HandleListCppClasses(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                          FSystemControlSocket Socket) {
  if (const FString Refusal = McpCppSource::PathRestrictedRefusal(); !Refusal.IsEmpty()) {
    Self->SendAutomationError(Socket, RequestId, Refusal, TEXT("PATH_NOT_PERMITTED"));
    return true;
  }
  const FString SourceDir = McpCppSource::SourceDir();
  if (McpIsLinkOnDisk(SourceDir.LeftChop(1))) {
    Self->SendAutomationError(Socket, RequestId, TEXT("The project's Source folder is a symbolic link, which can lead out of the project: "
                                                      "nothing in it is listed."), TEXT("PATH_NOT_PERMITTED"));
    return true;
  }
  FString ModuleName, Filter;
  Payload->TryGetStringField(TEXT("moduleName"), ModuleName);
  Payload->TryGetStringField(TEXT("filter"), Filter);
  TArray<FModuleContextInfo> Modules = GameProjectUtils::GetCurrentProjectModules();
  if (!ModuleName.IsEmpty()) {
    Modules = Modules.FilterByPredicate([&ModuleName](const FModuleContextInfo& Each) { return Each.ModuleName.Equals(ModuleName, ESearchCase::IgnoreCase); });
    if (Modules.IsEmpty()) {
      Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("The project has no module '%s'. Its modules: %s."), *ModuleName,
                                                                   *McpProjectModuleNames()), TEXT("MODULE_NOT_FOUND"));
      return true;
    }
  }
  const auto Matches = [&Filter](const FString& Text) { return Filter.IsEmpty() || Text.Contains(Filter, ESearchCase::IgnoreCase); };
  TArray<FString> Found;
  IFileManager::Get().FindFilesRecursive(Found, *SourceDir, TEXT("*"), true, false);
  Found.Sort();
  TArray<TSharedPtr<FJsonValue>> Files;
  TMap<FString, TArray<FString>> CppsByName;
  for (const FString& Each : Found) {
    const FString Full = FPaths::ConvertRelativePathToFull(Each);
    const FString Kind = McpCppSource::KindOf(Full);
    const FModuleContextInfo* Module = McpCppSource::ModuleOf(Full);
    if (Kind.IsEmpty() || (!ModuleName.IsEmpty() && (!Module || !Module->ModuleName.Equals(Modules[0].ModuleName)))) continue;
    if (!McpCppSource::LinkOnTheWay(Full).IsEmpty()) continue;
    const FString Relative = McpCppSource::ProjectRelative(Full);
    if (Module && Kind == TEXT("source")) CppsByName.FindOrAdd(Module->ModuleName + TEXT("/") + FPaths::GetBaseFilename(Full)).Add(Relative);
    if (!Matches(Relative)) continue;
    TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
    Row->SetStringField(TEXT("path"), Relative);
    if (Module) Row->SetStringField(TEXT("module"), Module->ModuleName);
    Row->SetStringField(TEXT("kind"), Kind);
    Row->SetNumberField(TEXT("sizeBytes"), static_cast<double>(IFileManager::Get().FileSize(*Full)));
    Files.Add(MakeShared<FJsonValueObject>(Row));
  }
  TArray<TSharedPtr<FJsonValue>> ModuleRows, Classes;
  for (const FModuleContextInfo& Module : Modules) {
    const bool bLoaded = FModuleManager::Get().IsModuleLoaded(FName(*Module.ModuleName));
    TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
    Row->SetStringField(TEXT("name"), Module.ModuleName);
    Row->SetStringField(TEXT("type"), EHostType::ToString(Module.ModuleType));
    Row->SetStringField(TEXT("sourceFolder"), FPaths::ConvertRelativePathToFull(Module.ModuleSourcePath));
    Row->SetBoolField(TEXT("loaded"), bLoaded);
    ModuleRows.Add(MakeShared<FJsonValueObject>(Row));
    const UPackage* Package = bLoaded ? FindPackage(nullptr, *(TEXT("/Script/") + Module.ModuleName)) : nullptr;
    if (!Package) continue;
    TArray<TSharedPtr<FJsonObject>> Rows;
    ForEachObjectWithPackage(Package, [&](UObject* Object) {
      TSharedPtr<FJsonObject> Type = CppTypeRow(Object, Module, CppsByName);
      if (Type && (Matches(Type->GetStringField(TEXT("name"))) || Matches(Type->HasField(TEXT("header")) ? Type->GetStringField(TEXT("header")) : FString()))) Rows.Add(Type);
      return true;
    }, MCP_GET_OBJECTS_NO_NESTED);
    Rows.Sort([](const TSharedPtr<FJsonObject>& A, const TSharedPtr<FJsonObject>& B) { return A->GetStringField(TEXT("name")) < B->GetStringField(TEXT("name")); });
    for (const TSharedPtr<FJsonObject>& Type : Rows) Classes.Add(MakeShared<FJsonValueObject>(Type));
  }
  TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
  Data->SetStringField(TEXT("projectDir"), FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()));
  Data->SetStringField(TEXT("sourceDir"), SourceDir);
  Data->SetArrayField(TEXT("modules"), ModuleRows);
  Data->SetArrayField(TEXT("classes"), Classes);
  Data->SetArrayField(TEXT("files"), Files);
  const FString Message = Modules.IsEmpty()
      ? FString::Printf(TEXT("%s has no C++ module: create_cpp_class makes one with its first class."), FApp::GetProjectName())
      : FString::Printf(TEXT("%s: %d module(s), %d class(es), struct(s) and enum(s), %d source file(s)%s."), FApp::GetProjectName(),
                        Modules.Num(), Classes.Num(), Files.Num(), Filter.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" matching '%s'"), *Filter));
  Self->SendAutomationResponse(Socket, RequestId, true, Message, Data, FString());
  return true;
}
} // namespace McpSystemControlHandlers
