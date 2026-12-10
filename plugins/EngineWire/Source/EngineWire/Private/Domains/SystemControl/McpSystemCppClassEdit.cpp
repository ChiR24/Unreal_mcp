// Copyright (c) 2025 EngineWire Contributors
//
// edit_cpp_class: write or change a project C++ class create_cpp_class made (or any class in the project's own Source),
// then compile it in the editor as the editor itself does. header or source gives a file's whole new text; each edit replaces one exact piece of the header's or the .cpp's
// text (it must stand there exactly once, so an edit never lands in the wrong place); every edit is checked before a
// file is written, and a refused one writes nothing. The compile is Live Coding where the session has it, else the
// engine's hot reload of the module (recompile, then reload, re-instancing what used the old classes); compile false
// leaves the files written for a build outside the editor (run_ubt).

#include "Domains/SystemControl/McpSystemPrivate.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Foundation/McpCapabilityPrincipal.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "EngineWireSubsystem.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/OutputDevice.h"
#include "Misc/HotReloadInterface.h"
#include "Modules/ModuleManager.h"
#include "UObject/UObjectGlobals.h"
#if WITH_LIVE_CODING
#include "ILiveCodingModule.h"
#endif

namespace McpSystemControlHandlers {
namespace {
struct FFileEdit {
  FString Path;
  FString Text;
  bool bChanged = false;
};

// The first place Find stands in Text at or after From; INDEX_NONE once From is past the end. FString::Find clamps a
// start past the last character back onto it, so a search from Text.Len() would find a match at the last character
// again and a loop stepping one past each match would never end.
int32 FindFrom(const FString& Text, const FString& Find, int32 From) {
  return From < Text.Len() ? Text.Find(Find, ESearchCase::CaseSensitive, ESearchDir::FromStart, From) : INDEX_NONE;
}

// How many places Find stands in Text, overlapping ones too: a find that can stand at two overlapping places (two of
// three equal lines) names no one place.
int32 Occurrences(const FString& Text, const FString& Find) {
  int32 Count = 0;
  for (int32 At = FindFrom(Text, Find, 0); At != INDEX_NONE; At = FindFrom(Text, Find, At + 1)) ++Count;
  return Count;
}

// Where Find stands in Text when each \n of Find stands for a line break of Text, \n or \r\n alike: read_cpp_class gives
// a file's lines without their endings, so a find built from them carries \n where the file may have either, and a file
// written on Windows and edited on Linux (or the other way) has both. OutCount is how often it stands there, overlapping
// places too; the first place is [OutStart, OutEnd) in Text.
void FindAcrossLineEnds(const FString& Text, const FString& Find, int32& OutCount, int32& OutStart, int32& OutEnd) {
  // Text with each \r\n as \n, and where each of its characters starts in Text (one more entry for its end).
  FString Plain;
  TArray<int32> Origin;
  Plain.Reserve(Text.Len());
  Origin.Reserve(Text.Len() + 1);
  for (int32 At = 0; At < Text.Len(); ++At) {
    Origin.Add(At);
    if (Text[At] == TEXT('\r') && At + 1 < Text.Len() && Text[At + 1] == TEXT('\n')) ++At;
    Plain.AppendChar(Text[At]);
  }
  Origin.Add(Text.Len());
  const FString Wanted = Find.Replace(TEXT("\r\n"), TEXT("\n"));
  OutCount = 0;
  for (int32 At = FindFrom(Plain, Wanted, 0); At != INDEX_NONE; At = FindFrom(Plain, Wanted, At + 1)) {
    if (OutCount++ == 0) {
      OutStart = Origin[At];
      OutEnd = Origin[At + Wanted.Len()];
    }
  }
}

// The compiler's error lines while the compile runs (UBT's output reaches the log), at most 40.
class FErrorLines : public FOutputDevice {
public:
  TArray<FString> Lines;
  virtual void Serialize(const TCHAR* Text, ELogVerbosity::Type Verbosity, const FName& Category) override {
    // The compiler's own lines (clang: file:line:col: error: ..., MSVC: file(line): error C...), one per line of a block.
    TArray<FString> Parts;
    FString(Text).ParseIntoArrayLines(Parts);
    for (const FString& Part : Parts) {
      if (Lines.Num() < 40 && (Part.Contains(TEXT(": error")) || Part.Contains(TEXT(": fatal error"))) && !Lines.Contains(Part.TrimStartAndEnd())) {
        Lines.Add(Part.TrimStartAndEnd());
      }
    }
  }
  virtual bool CanBeUsedOnMultipleThreads() const override { return true; }
};

// The editor's own compile of the module: what it did and whether it worked.
bool Compile(const FString& ModuleName, FString& OutMethod, FString& OutResult, FOutputDevice& Ar) {
#if WITH_LIVE_CODING
  ILiveCodingModule* LiveCoding = FModuleManager::GetModulePtr<ILiveCodingModule>(LIVE_CODING_MODULE_NAME);
  if (LiveCoding && LiveCoding->IsEnabledForSession()) {
    OutMethod = TEXT("live_coding");
    ELiveCodingCompileResult Result = ELiveCodingCompileResult::NotStarted;
    LiveCoding->Compile(ELiveCodingCompileFlags::WaitForCompletion, &Result);
    static const TCHAR* Names[] = {TEXT("success"), TEXT("no_changes"), TEXT("in_progress"), TEXT("compile_still_active"),
                                   TEXT("not_started"), TEXT("failure"), TEXT("cancelled")};
    OutResult = Names[FMath::Min<int32>(int32(Result), UE_ARRAY_COUNT(Names) - 1)];
    return Result == ELiveCodingCompileResult::Success || Result == ELiveCodingCompileResult::NoChanges;
  }
#endif
#if WITH_HOT_RELOAD
  OutMethod = TEXT("hot_reload");
  IHotReloadInterface& HotReload = FModuleManager::LoadModuleChecked<IHotReloadInterface>(TEXT("HotReload"));
  const bool bOk = HotReload.RecompileModule(FName(*ModuleName), Ar, ERecompileModuleFlags::ReloadAfterRecompile);
  OutResult = bOk ? TEXT("success") : TEXT("failure");
  return bOk;
#else
  OutMethod = TEXT("none");
  OutResult = TEXT("this editor can neither hot reload nor Live Code: build with run_ubt with the editor closed");
  return false;
#endif
}
} // namespace

bool HandleEditCppClass(UEngineWireSubsystem* Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                        FSystemControlSocket Socket) {
  const auto Refuse = [Self, &Socket, &RequestId](const FString& Message, const TCHAR* Code) {
    Self->SendAutomationError(Socket, RequestId, Message, Code);
    return true;
  };
  if (McpCapabilityPrincipal::ActiveRequestIsRemote()) {
    return Refuse(TEXT("An app signed in from outside this machine cannot write, compile or remove C++ code: compiled code runs on this computer. Nothing was changed."), TEXT("REMOTE_NOT_PERMITTED"));
  }
  if (McpCapabilityPrincipal::ActiveRequestIsPathRestricted()) {
    return Refuse(TEXT("A C++ class lives in the project's Source folder, under none of the caller's allowed paths, and compiled code is held to no path. Nothing was changed."), TEXT("PATH_NOT_PERMITTED"));
  }
  FMcpClassFiles Found;
  FString Error, ErrorCode;
  if (!McpFindClassFiles(Payload, Found, Error, ErrorCode)) {
    return Refuse(Error, *ErrorCode);
  }
  if (Found.Headers.Num() > 1 || Found.Cpps.Num() > 1) {
    return Refuse(FString::Printf(TEXT("Module %s has more than one file named %s: which belongs to the class is not clear, so "
                                       "nothing was changed."), *Found.ModuleName, *Found.BaseName), TEXT("AMBIGUOUS_CLASS"));
  }
  static const TArray<TSharedPtr<FJsonValue>> NoEdits;
  const TArray<TSharedPtr<FJsonValue>>* Edits = &NoEdits;
  Payload->TryGetArrayField(TEXT("edits"), Edits);
  FString Whole[2];
  const bool bWhole[2] = {Payload->TryGetStringField(TEXT("header"), Whole[0]), Payload->TryGetStringField(TEXT("source"), Whole[1])};
  if (Edits->IsEmpty() && !bWhole[0] && !bWhole[1]) {
    return Refuse(TEXT("Send header or source (a file's whole new text), or edits [{file: header or source, find, replace}]."), TEXT("INVALID_ARGUMENT"));
  }
  bool bCompile = true;
  Payload->TryGetBoolField(TEXT("compile"), bCompile);
  FFileEdit Files[2];
  if (Found.Headers.Num() == 1) Files[0].Path = Found.Headers[0];
  if (Found.Cpps.Num() == 1) Files[1].Path = Found.Cpps[0];
  for (FFileEdit& File : Files) {
    if (!File.Path.IsEmpty() && !FFileHelper::LoadFileToString(File.Text, *File.Path)) {
      return Refuse(FString::Printf(TEXT("Could not read %s."), *File.Path), TEXT("READ_FAILED"));
    }
  }
  // A whole new text first, then every edit, in order, on the text as the edits before it left it; nothing is written until all of them stand.
  for (int32 Slot = 0; Slot < 2; ++Slot) {
    if (!bWhole[Slot]) continue;
    if (Files[Slot].Path.IsEmpty()) {
      return Refuse(FString::Printf(TEXT("%s has no %s file to write."), *Found.BaseName, Slot == 0 ? TEXT(".h") : TEXT(".cpp")), TEXT("FILE_NOT_FOUND"));
    }
    Files[Slot].Text = Whole[Slot];
    Files[Slot].bChanged = true;
  }
  for (int32 At = 0; At < Edits->Num(); ++At) {
    const TSharedPtr<FJsonObject>* Edit = nullptr;
    FString Which, Find, Replace;
    if (!(*Edits)[At]->TryGetObject(Edit) || !(*Edit)->TryGetStringField(TEXT("file"), Which) ||
        !(*Edit)->TryGetStringField(TEXT("find"), Find) || !(*Edit)->TryGetStringField(TEXT("replace"), Replace) || Find.IsEmpty()) {
      return Refuse(FString::Printf(TEXT("edits[%d]: {file: header or source, find (non-empty), replace}."), At), TEXT("INVALID_ARGUMENT"));
    }
    const int32 Slot = Which == TEXT("header") ? 0 : Which == TEXT("source") ? 1 : INDEX_NONE;
    if (Slot == INDEX_NONE) {
      return Refuse(FString::Printf(TEXT("edits[%d]: file is header or source, not '%s'."), At, *Which), TEXT("INVALID_ARGUMENT"));
    }
    FFileEdit& File = Files[Slot];
    if (File.Path.IsEmpty()) {
      return Refuse(FString::Printf(TEXT("edits[%d]: %s has no %s file."), At, *Found.BaseName, Slot == 0 ? TEXT(".h") : TEXT(".cpp")),
                    TEXT("FILE_NOT_FOUND"));
    }
    // A find that stands as written is edited as written. One over several lines that stands nowhere as written (built
    // from read_cpp_class's lines, joined with \n, in a file whose lines end with \r\n, wholly or in part) is matched with
    // each \n standing for the line break there, and its replacement takes the line ending most of that block has.
    int32 Count = Occurrences(File.Text, Find), Start = File.Text.Find(Find, ESearchCase::CaseSensitive), End = Start + Find.Len();
    if (Count == 0 && Find.Contains(TEXT("\n"))) {
      FindAcrossLineEnds(File.Text, Find, Count, Start, End);
      if (Count == 1) {
        Replace = Replace.Replace(TEXT("\r\n"), TEXT("\n"));
        if (McpUsesCrlf(File.Text.Mid(Start, End - Start))) Replace = Replace.Replace(TEXT("\n"), TEXT("\r\n"));
      }
    }
    if (Count != 1) {
      return Refuse(FString::Printf(TEXT("edits[%d]: the text to find stands %d times in %s, not once: nothing was changed. Give "
                                         "more of the surrounding text so it names one place."), At, Count, *File.Path),
                    Count == 0 ? TEXT("TEXT_NOT_FOUND") : TEXT("TEXT_NOT_UNIQUE"));
    }
    File.Text = File.Text.Left(Start) + Replace + File.Text.Mid(End);
    File.bChanged = true;
  }
  TArray<FString> Written;
  for (FFileEdit& File : Files) {
    if (!File.bChanged) continue;
    if (FPlatformFileManager::Get().GetPlatformFile().IsReadOnly(*File.Path)) {
      return Refuse(FString::Printf(TEXT("%s is read-only (checked in to source control?): check it out first."), *File.Path),
                    TEXT("FILE_READ_ONLY"));
    }
  }
  for (FFileEdit& File : Files) {
    if (!File.bChanged) continue;
    if (!FFileHelper::SaveStringToFile(File.Text, *File.Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)) {
      return Refuse(FString::Printf(TEXT("Could not write %s (written before it: %s)."), *File.Path, *FString::Join(Written, TEXT(", "))),
                    TEXT("WRITE_FAILED"));
    }
    Written.Add(File.Path);
  }
  TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
  Data->SetStringField(TEXT("moduleName"), Found.ModuleName);
  Data->SetArrayField(TEXT("written"), McpHandlerUtils::ToJsonStringArray(Written));
  Data->SetNumberField(TEXT("editsApplied"), Edits->Num());
  Data->SetStringField(TEXT("headerPath"), Files[0].Path);
  Data->SetStringField(TEXT("cppPath"), Files[1].Path);
  if (!bCompile) {
    Data->SetBoolField(TEXT("compiled"), false);
    Self->SendAutomationResponse(Socket, RequestId, true,
                                 FString::Printf(TEXT("Edited %s (%d edit(s)); not compiled, as asked."), *Found.BaseName, Edits->Num()), Data, FString());
    return true;
  }
  FString Method, Result;
  FErrorLines Errors;
  GLog->AddOutputDevice(&Errors);
  const bool bCompiled = Compile(Found.ModuleName, Method, Result, Errors);
  GLog->RemoveOutputDevice(&Errors);
  if (!Errors.Lines.IsEmpty()) Data->SetArrayField(TEXT("errors"), McpHandlerUtils::ToJsonStringArray(Errors.Lines));
  Data->SetBoolField(TEXT("compiled"), bCompiled);
  Data->SetStringField(TEXT("compileMethod"), Method);
  Data->SetStringField(TEXT("compileResult"), Result);
  if (const UClass* Class = FindObject<UClass>(nullptr, *FString::Printf(TEXT("/Script/%s.%s"), *Found.ModuleName, *Found.BaseName))) {
    Data->SetStringField(TEXT("classPath"), Class->GetPathName());
  }
  if (!bCompiled) {
    Self->SendAutomationResponse(Socket, RequestId, false,
                                 FString::Printf(TEXT("Edited %s, but the %s compile did not succeed (%s)%s; the edits stay written."),
                                                      *Found.BaseName, *Method, *Result,
                                                      Errors.Lines.IsEmpty() ? TEXT("") : *(TEXT(": ") + Errors.Lines[0])),
                                 Data, TEXT("COMPILE_FAILED"));
    return true;
  }
  Self->SendAutomationResponse(Socket, RequestId, true,
                               FString::Printf(TEXT("Edited %s and compiled it (%s, %s)."), *Found.BaseName, *Method, *Result), Data, FString());
  return true;
}
} // namespace McpSystemControlHandlers
