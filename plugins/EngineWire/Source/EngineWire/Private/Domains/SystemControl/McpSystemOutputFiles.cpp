#include "Domains/SystemControl/McpSystemPrivate.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Domains/Log/McpLogReaders.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPaths.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "HAL/FileManager.h"
#include "EngineWireSubsystem.h"
#include "Misc/Paths.h"

// Screenshots, captures and environment snapshots are files the MCP writes itself, and
// nothing in the tool could remove them again: cleaning up after a check meant
// reaching into the project from a shell. These two actions reach exactly the
// folders the MCP writes into and nothing else.
namespace McpSystemControlHandlers {
namespace {

constexpr int32 DefaultListedOutputFiles = 100;
constexpr int32 MaxListedOutputFiles = 500;

FString ProjectRootFull() {
  FString Root = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
  FPaths::NormalizeDirectoryName(Root);
  return Root;
}

// The screenshot folder, the captures folder (contact sheets, capture passes), EngineWire's own folder (recipes,
// the asset index and captions, level layout images, plugins remove_plugin moved aside), the exports folder
// (export_mesh writes there unless told otherwise), the thumbnails folder (process_asset thumbnail's outputPath), the
// texture exports folder (export_texture's default), the video captures folder (start_video_capture's frames and
// video), the profiling folder (start_profiling's CSV and stats files, the Insights traces) and the three snapshot
// roots the snapshot path check accepts (EnvironmentSnapshotPaths), project-relative.
const TCHAR* const OutputRoots[] = {TEXT("Saved/Screenshots"), TEXT("Saved/Captures"), TEXT("Saved/EngineWire"),
                                    TEXT("Saved/Exports"), TEXT("Saved/Thumbnails"), TEXT("Saved/TextureExports"),
                                    TEXT("Saved/VideoCaptures"), TEXT("Saved/Profiling"), TEXT("Saved/unreal-mcp"),
                                    TEXT("tmp/unreal-mcp"), TEXT("temp/unreal-mcp")};

// Where a caller puts files of its own, to import or to read into a script: read, never listed or deleted.
const TCHAR* const ImportsRoot = TEXT("Saved/Imports");

FString RootsText(bool bToRead = false) {
  const FString Roots = FString::JoinBy(OutputRoots, TEXT(", "), [](const TCHAR* Root) { return FString(Root); });
  return bToRead ? Roots + TEXT(", ") + ImportsRoot + TEXT(" for a file of your own") : Roots;
}

struct FMcpOutputFileEntry {
  FString Full;
  FDateTime Modified;
};

int32 ReadClampedInt(const TSharedPtr<FJsonObject>& Payload, const TCHAR* Field, int32 Default, int32 Min,
                     int32 Max) {
  double Value = Default;
  Payload->TryGetNumberField(Field, Value);
  return static_cast<int32>(FMath::Clamp(Value, static_cast<double>(Min), static_cast<double>(Max)));
}

}  // namespace

bool ResolveOutputFile(FString& Path, FString& OutFull, FString& OutRootFull, FString& OutErrorCode, FString& OutError, bool bToRead) {
  Path.TrimStartAndEndInline();
  Path.ReplaceInline(TEXT("\\"), TEXT("/"));
  OutErrorCode.Reset();
  OutError.Reset();
  OutRootFull.Reset();
  // An absolute path inside the project, as a capture's reply names its file (thumbnail_sheet's file), is the
  // project-relative path it stands for.
  const FString Project = ProjectRootFull();
  if (!Path.IsEmpty() && !FPaths::IsRelative(Path)) {
    FString Absolute = FPaths::ConvertRelativePathToFull(Path);
    FPaths::NormalizeFilename(Absolute);
    if (Absolute.StartsWith(Project + TEXT("/"), McpFileNameCase)) {
      Path = Absolute.RightChop(Project.Len() + 1);
    }
  }
  if (Path.IsEmpty() || Path.Contains(TEXT("..")) || FPaths::IsDrive(Path.Left(2)) || Path.StartsWith(TEXT("/"))) {
    OutErrorCode = TEXT("INVALID_ARGUMENT");
    OutError = FString::Printf(TEXT("`%s` must be a file under %s: project-relative as list_output_files shows it, or absolute inside the project."),
                               *Path, *RootsText(bToRead));
    return false;
  }
  // Through the shared project-file resolver, which refuses a symbolic link or junction on the way: a link inside an
  // output root sent the delete, and the walk that removes emptied folders, outside the project.
  FString& Full = OutFull;
  FString ResolveError;
  const bool bResolved = McpResolveProjectFilePath(Path, Full, ResolveError);
  for (const TCHAR* Root : OutputRoots) {
    if (bResolved && Full.StartsWith(Project / Root + TEXT("/"), McpFileNameCase)) OutRootFull = Project / Root;
  }
  if (bToRead && bResolved && Full.StartsWith(Project / ImportsRoot + TEXT("/"), McpFileNameCase)) OutRootFull = Project / ImportsRoot;
  if (!bResolved) {
    OutErrorCode = TEXT("PATH_OUTSIDE_OUTPUT_ROOTS");
    OutError = FString::Printf(TEXT("%s does not resolve inside the project: %s"), *Path, *ResolveError);
  } else if (OutRootFull.IsEmpty()) {
    OutErrorCode = TEXT("PATH_OUTSIDE_OUTPUT_ROOTS");
    OutError = FString::Printf(TEXT("Only files the MCP writes are reached here (%s); %s is outside them."),
                               *RootsText(bToRead), *Path);
  } else if (!IFileManager::Get().FileExists(*Full)) {
    OutErrorCode = TEXT("FILE_NOT_FOUND");
    OutError = FString::Printf(TEXT("No file at %s; list_output_files shows what exists."), *Path);
  }
  return OutErrorCode.IsEmpty();
}

namespace {

// Deletes one project-relative output file and describes the outcome. An
// empty ErrorCode on the returned entry means the file is gone.
TSharedPtr<FJsonObject> DeleteOneOutputFile(FString Path, FString& OutErrorCode, FString& OutError) {
  FString Full;
  FString RootFull;
  const bool bFound = ResolveOutputFile(Path, Full, RootFull, OutErrorCode, OutError);
  TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
  Entry->SetStringField(TEXT("path"), Path);
  Entry->SetBoolField(TEXT("deleted"), false);
  if (bFound) {
    const bool bDeleted = IFileManager::Get().Delete(*Full, false, false, true);
    const bool bExistsAfter = IFileManager::Get().FileExists(*Full);
    // A folder the delete leaves empty goes too, up to its root: a moved-aside plugin's folders went with its last
    // file. A folder still holding anything refuses a delete that is not a tree delete, which ends the walk.
    for (FString Dir = FPaths::GetPath(Full); !bExistsAfter && Dir.Len() > RootFull.Len() &&
                                              IFileManager::Get().DeleteDirectory(*Dir, false, false);
         Dir = FPaths::GetPath(Dir)) {
    }
    Entry->SetBoolField(TEXT("deleted"), bDeleted && !bExistsAfter);
    Entry->SetBoolField(TEXT("existsAfter"), bExistsAfter);
    if (!bDeleted || bExistsAfter) {
      OutErrorCode = TEXT("DELETE_FAILED");
      OutError = FString::Printf(TEXT("Could not delete %s (read-only or in use)."), *Path);
    }
  }
  if (!OutErrorCode.IsEmpty()) {
    Entry->SetStringField(TEXT("errorCode"), OutErrorCode);
    Entry->SetStringField(TEXT("error"), OutError);
  }
  return Entry;
}

}  // namespace

bool HandleListOutputFiles(UEngineWireSubsystem* Self, const FString& RequestId,
                           const TSharedPtr<FJsonObject>& Payload,
                           FSystemControlSocket RequestingSocket) {
  // The output folders hold every caller's screenshots, exports and reports, and read_output_file is refused a caller held
  // to paths for that reason: so is their listing, whose file names said what other callers made.
  FString Refusal;
  if (McpLogReaders::RefuseWholeEditorRecord(TEXT("The MCP's output folders record"), Refusal)) {
    Self->SendAutomationError(RequestingSocket, RequestId, Refusal, TEXT("PATH_NOT_PERMITTED"));
    return true;
  }
  const int32 Limit = ReadClampedInt(Payload, TEXT("limit"), DefaultListedOutputFiles, 1, MaxListedOutputFiles);
  const int32 Offset = ReadClampedInt(Payload, TEXT("offset"), 0, 0, MAX_int32);
  FString RootFilter;
  FString Extension;
  Payload->TryGetStringField(TEXT("root"), RootFilter);
  Payload->TryGetStringField(TEXT("extension"), Extension);
  RootFilter.TrimStartAndEndInline();
  RootFilter.ReplaceInline(TEXT("\\"), TEXT("/"));
  while (RootFilter.EndsWith(TEXT("/"))) {
    RootFilter.LeftChopInline(1);
  }
  Extension.TrimStartAndEndInline();
  while (Extension.StartsWith(TEXT("."))) {
    Extension.RightChopInline(1);
  }

  const FString Project = ProjectRootFull();
  TArray<FMcpOutputFileEntry> Found;
  bool bRootKnown = RootFilter.IsEmpty();
  for (const TCHAR* Root : OutputRoots) {
    if (!RootFilter.IsEmpty() && !RootFilter.Equals(Root, ESearchCase::IgnoreCase)) {
      continue;
    }
    bRootKnown = true;
    TArray<FString> InRoot;
    IFileManager::Get().FindFilesRecursive(InRoot, *(Project / Root), TEXT("*"), true, false);
    // A folder reached through a symbolic link or junction lies outside the project: the delete refuses what is under
    // it, and the listing leaves it out. Asked once a folder, since the resolver walks every segment of the path.
    TMap<FString, bool> FolderInProject;
    for (const FString& File : InRoot) {
      if (!Extension.IsEmpty() && !FPaths::GetExtension(File).Equals(Extension, ESearchCase::IgnoreCase)) {
        continue;
      }
      const FString Folder = FPaths::GetPath(File);
      const bool* bKnown = FolderInProject.Find(Folder);
      if (!bKnown) {
        FString Relative = Folder;
        FPaths::MakePathRelativeTo(Relative, *(Project + TEXT("/")));
        FString Resolved;
        FString Ignored;
        bKnown = &FolderInProject.Add(Folder, McpResolveProjectFilePath(Relative, Resolved, Ignored));
      }
      if (*bKnown) {
        Found.Add({File, IFileManager::Get().GetTimeStamp(*File)});
      }
    }
  }
  if (!bRootKnown) {
    Self->SendAutomationError(RequestingSocket, RequestId,
                              FString::Printf(TEXT("Unknown root `%s`; use one of %s."), *RootFilter, *RootsText()),
                              TEXT("INVALID_ARGUMENT"));
    return true;
  }
  // Newest first; the path breaks ties so paging is stable between calls.
  Found.Sort([](const FMcpOutputFileEntry& A, const FMcpOutputFileEntry& B) {
    return A.Modified != B.Modified ? A.Modified > B.Modified : A.Full < B.Full;
  });

  TArray<TSharedPtr<FJsonValue>> Files;
  for (int32 Index = Offset; Index < Found.Num() && Files.Num() < Limit; ++Index) {
    const FString& File = Found[Index].Full;
    FString Relative = File;
    FPaths::MakePathRelativeTo(Relative, *(Project + TEXT("/")));
    TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
    Entry->SetStringField(TEXT("path"), Relative);
    Entry->SetNumberField(TEXT("sizeBytes"), static_cast<double>(IFileManager::Get().FileSize(*File)));
    Entry->SetStringField(TEXT("modified"), Found[Index].Modified.ToIso8601());
    Files.Add(MakeShared<FJsonValueObject>(Entry));
  }

  const bool bHasMore = Offset + Files.Num() < Found.Num();
  TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
  Resp->SetArrayField(TEXT("files"), Files);
  Resp->SetNumberField(TEXT("total"), Found.Num());
  Resp->SetNumberField(TEXT("returned"), Files.Num());
  Resp->SetNumberField(TEXT("offset"), Offset);
  Resp->SetBoolField(TEXT("hasMore"), bHasMore);
  if (bHasMore) {
    Resp->SetNumberField(TEXT("nextOffset"), Offset + Files.Num());
  }
  Resp->SetStringField(TEXT("roots"), RootFilter.IsEmpty() ? RootsText() : RootFilter);
  const FString Message = FString::Printf(TEXT("%d of %d MCP output file(s), newest first"), Files.Num(), Found.Num());
  Self->SendAutomationResponse(RequestingSocket, RequestId, true, Message, Resp);
  return true;
}

bool HandleDeleteOutputFile(UEngineWireSubsystem* Self, const FString& RequestId,
                            const TSharedPtr<FJsonObject>& Payload,
                            FSystemControlSocket RequestingSocket) {
  FString Refusal; // nor may it delete what other callers made there
  if (McpLogReaders::RefuseWholeEditorRecord(TEXT("The MCP's output folders record"), Refusal)) {
    Self->SendAutomationError(RequestingSocket, RequestId, Refusal, TEXT("PATH_NOT_PERMITTED"));
    return true;
  }
  const TArray<TSharedPtr<FJsonValue>>* PathValues = nullptr;
  if (!Payload->TryGetArrayField(TEXT("paths"), PathValues) || PathValues == nullptr) {
    FString Path;
    Payload->TryGetStringField(TEXT("path"), Path);
    FString ErrorCode;
    FString Error;
    TSharedPtr<FJsonObject> Resp = DeleteOneOutputFile(Path, ErrorCode, Error);
    if (!ErrorCode.IsEmpty()) {
      Self->SendAutomationError(RequestingSocket, RequestId, Error, ErrorCode);
      return true;
    }
    // The receipt's changes[] reads changedEntities; `path` alone left it empty.
    Resp->SetArrayField(TEXT("changedEntities"),
                        TArray<TSharedPtr<FJsonValue>>{MakeShared<FJsonValueString>(Resp->GetStringField(TEXT("path")))});
    Self->SendAutomationResponse(RequestingSocket, RequestId, true,
                                 FString::Printf(TEXT("Deleted %s"), *Resp->GetStringField(TEXT("path"))), Resp);
    return true;
  }

  if (PathValues->Num() == 0) {
    Self->SendAutomationError(RequestingSocket, RequestId,
                              TEXT("`paths` is empty; pass the files list_output_files shows."),
                              TEXT("INVALID_ARGUMENT"));
    return true;
  }
  TArray<TSharedPtr<FJsonValue>> Results;
  TArray<TSharedPtr<FJsonValue>> DeletedPaths;
  for (const TSharedPtr<FJsonValue>& Value : *PathValues) {
    FString Path;
    if (Value.IsValid()) {
      Value->TryGetString(Path);
    }
    FString ErrorCode;
    FString Error;
    const TSharedPtr<FJsonObject> Entry = DeleteOneOutputFile(Path, ErrorCode, Error);
    Results.Add(MakeShared<FJsonValueObject>(Entry));
    if (ErrorCode.IsEmpty()) {
      DeletedPaths.Add(MakeShared<FJsonValueString>(Entry->GetStringField(TEXT("path"))));
    }
  }
  const int32 DeletedCount = DeletedPaths.Num();
  const int32 FailedCount = Results.Num() - DeletedCount;
  TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
  Resp->SetArrayField(TEXT("results"), Results);
  if (DeletedCount > 0) {
    Resp->SetArrayField(TEXT("changedEntities"), DeletedPaths);
  }
  Resp->SetNumberField(TEXT("deletedCount"), DeletedCount);
  Resp->SetNumberField(TEXT("failedCount"), FailedCount);
  const FString Message = FString::Printf(TEXT("Deleted %d of %d file(s)"), DeletedCount, Results.Num());
  // Any path that was not deleted fails the call; results[] says which and why.
  Self->SendAutomationResponse(RequestingSocket, RequestId, FailedCount == 0, Message, Resp,
                               FailedCount == 0 ? FString() : TEXT("PARTIAL_DELETE"));
  return true;
}

}  // namespace McpSystemControlHandlers
