// Copyright (c) 2025 EngineWire Contributors
//
// read_cpp_class: a project C++ file as its lines. A class's header or .cpp by className (found as edit_cpp_class finds
// it), or any C++ source file under the project's Source folder by file; startLine and lineCount read part of it. The
// lines are the file's exact text without line endings, so a piece of them is a find edit_cpp_class accepts. A file
// outside the project's Source folder is never read, nor any file for a caller held to path prefixes
// (PATH_NOT_PERMITTED).

#include "Domains/SystemControl/CppSource/McpCppSource.h"
#include "Domains/SystemControl/McpSystemPrivate.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "EngineWireSubsystem.h"
#include "GameProjectUtils.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace McpSystemControlHandlers {
bool McpUsesCrlf(const FString& Text) {
  int32 Crlf = 0, Lf = 0;
  for (int32 At = 0; At < Text.Len(); ++At) {
    if (Text[At] != TEXT('\n')) continue;
    if (At > 0 && Text[At - 1] == TEXT('\r')) ++Crlf;
    else ++Lf;
  }
  return Crlf > Lf;
}

namespace {
// file as sent, resolved inside the project's Source folder; false with the refusal otherwise.
bool ResolveSourceFile(const FString& File, FString& OutPath, FString& OutError, FString& OutCode) {
  FString Full = FPaths::IsRelative(File) ? FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / File) : File;
  FPaths::NormalizeFilename(Full);
  const FString SourceDir = McpCppSource::SourceDir();
  if (!FPaths::CollapseRelativeDirectories(Full) || !FPaths::IsUnderDirectory(Full, SourceDir)) {
    OutError = FString::Printf(TEXT("'%s' is not under the project's Source folder (%s): only the project's own C++ source is read."), *File, *SourceDir);
    OutCode = TEXT("PATH_NOT_PERMITTED");
    return false;
  }
  if (McpCppSource::KindOf(Full).IsEmpty()) {
    OutError = FString::Printf(TEXT("'%s' is not a C++ source file: headers (.h .hpp .hh .hxx .inl), .cpp files (.cpp .cc .cxx .c "
                                    ".ispc) and .cs rules are read."), *File);
    OutCode = TEXT("INVALID_ARGUMENT");
    return false;
  }
  if (!FPaths::FileExists(Full)) {
    OutError = FString::Printf(TEXT("No file %s: list_cpp_classes lists the project's source files."), *McpCppSource::ProjectRelative(Full));
    OutCode = TEXT("FILE_NOT_FOUND");
    return false;
  }
  if (McpCppSource::ReachedThroughLink(Full)) {
    OutError = FString::Printf(TEXT("%s is reached through a symbolic link, which can lead out of the Source folder: it is not read."),
                               *McpCppSource::ProjectRelative(Full));
    OutCode = TEXT("PATH_NOT_PERMITTED");
    return false;
  }
  OutPath = Full;
  return true;
}
} // namespace

bool HandleReadCppClass(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                        FSystemControlSocket Socket) {
  const auto Refuse = [Self, &Socket, &RequestId](const FString& Message, const FString& Code) {
    Self->SendAutomationError(Socket, RequestId, Message, Code);
    return true;
  };
  if (const FString Refusal = McpCppSource::PathRestrictedRefusal(); !Refusal.IsEmpty()) {
    return Refuse(Refusal, TEXT("PATH_NOT_PERMITTED"));
  }
  FString File, Part = TEXT("header"), Path, Error, Code;
  const bool bByFile = Payload->TryGetStringField(TEXT("file"), File);
  const bool bPart = Payload->TryGetStringField(TEXT("part"), Part);
  if (bByFile && (Payload->HasField(TEXT("className")) || Payload->HasField(TEXT("moduleName")) || bPart)) {
    return Refuse(TEXT("Send className (with moduleName and part), or file, not both."), TEXT("INVALID_ARGUMENT"));
  }
  if (Part != TEXT("header") && Part != TEXT("source")) {
    return Refuse(FString::Printf(TEXT("part is header or source, not '%s'."), *Part), TEXT("INVALID_ARGUMENT"));
  }
  FMcpClassFiles Found;
  if (bByFile) {
    if (!ResolveSourceFile(File, Path, Error, Code)) return Refuse(Error, Code);
  } else {
    if (!McpFindClassFiles(Payload, Found, Error, Code)) return Refuse(Error, Code);
    const TArray<FString>& Files = Part == TEXT("header") ? Found.Headers : Found.Cpps;
    if (Files.Num() != 1) {
      return Files.IsEmpty()
          ? Refuse(FString::Printf(TEXT("%s has no %s file in %s."), *Found.BaseName, Part == TEXT("header") ? TEXT(".h") : TEXT(".cpp"),
                                   *Found.ModuleName), TEXT("FILE_NOT_FOUND"))
          : Refuse(FString::Printf(TEXT("Module %s has more than one file named %s: read one by file (%s)."), *Found.ModuleName,
                                   *FPaths::GetCleanFilename(Files[0]), *FString::JoinBy(Files, TEXT(", "), &McpCppSource::ProjectRelative)),
                   TEXT("AMBIGUOUS_CLASS"));
    }
    Path = Files[0];
    if (McpCppSource::ReachedThroughLink(Path)) {
      return Refuse(FString::Printf(TEXT("%s is reached through a symbolic link, which can lead out of the Source folder: it is not read."),
                                    *McpCppSource::ProjectRelative(Path)),
                    TEXT("PATH_NOT_PERMITTED"));
    }
  }
  FString Text;
  if (!FFileHelper::LoadFileToString(Text, *Path)) return Refuse(FString::Printf(TEXT("Could not read %s."), *Path), TEXT("READ_FAILED"));
  TArray<FString> Lines;
  Text.ParseIntoArray(Lines, TEXT("\n"), false);
  if (Text.EndsWith(TEXT("\n")) && Lines.Num() > 0) Lines.Pop();
  for (FString& Line : Lines) Line.RemoveFromEnd(TEXT("\r"));
  double StartNumber = 1.0, CountNumber = 0.0;
  Payload->TryGetNumberField(TEXT("startLine"), StartNumber);
  const bool bCount = Payload->TryGetNumberField(TEXT("lineCount"), CountNumber);
  if (!(StartNumber >= 1.0) || (bCount && !(CountNumber >= 1.0))) {
    return Refuse(TEXT("startLine and lineCount are 1 or more."), TEXT("INVALID_ARGUMENT"));
  }
  // Both are compared as sent before either becomes an int32, so a count past the end (2147483647) reads to the end.
  if (StartNumber > FMath::Max(Lines.Num(), 1)) {
    return Refuse(FString::Printf(TEXT("startLine %.0f is past the end: %s has %d lines."), StartNumber, *McpCppSource::ProjectRelative(Path),
                                  Lines.Num()),
                  TEXT("INVALID_ARGUMENT"));
  }
  const int32 Start = static_cast<int32>(StartNumber);
  const int32 Left = Lines.Num() - (Start - 1);
  const int32 End = Start - 1 + (bCount && CountNumber < Left ? static_cast<int32>(CountNumber) : Left);
  TArray<TSharedPtr<FJsonValue>> Rows;
  for (int32 At = Start - 1; At < End; ++At) Rows.Add(MakeShared<FJsonValueString>(Lines[At]));
  const FString Relative = McpCppSource::ProjectRelative(Path);
  TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
  Data->SetStringField(TEXT("file"), Relative);
  Data->SetStringField(TEXT("path"), Path);
  const FModuleContextInfo* Module = McpCppSource::ModuleOf(Path);
  if (Module) Data->SetStringField(TEXT("moduleName"), Module->ModuleName);
  Data->SetNumberField(TEXT("totalLines"), Lines.Num());
  Data->SetNumberField(TEXT("startLine"), Start);
  Data->SetArrayField(TEXT("lines"), Rows);
  Data->SetStringField(TEXT("lineEnding"), McpUsesCrlf(Text) ? TEXT("crlf") : TEXT("lf"));
  // By className: the class's other file is the natural next read.
  const TArray<FString>& Other = Part == TEXT("header") ? Found.Cpps : Found.Headers;
  if (!bByFile && Other.Num() == 1) {
    TSharedPtr<FJsonObject> Next = MakeShared<FJsonObject>();
    Next->SetStringField(TEXT("className"), Found.BaseName);
    Next->SetStringField(TEXT("moduleName"), Found.ModuleName);
    Next->SetStringField(TEXT("part"), Part == TEXT("header") ? TEXT("source") : TEXT("header"));
    Data->SetObjectField(TEXT("nextCall"), McpHandlerUtils::MakeExecuteCall(TEXT("system_control"), TEXT("read_cpp_class"), Next));
  }
  Self->SendAutomationResponse(Socket, RequestId, true,
                               FString::Printf(TEXT("%s: lines %d-%d of %d."), *Relative, Rows.IsEmpty() ? 0 : Start, Start - 1 + Rows.Num(), Lines.Num()),
                               Data, FString());
  return true;
}
} // namespace McpSystemControlHandlers
