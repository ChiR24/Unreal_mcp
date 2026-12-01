#include "Core/Compatibility/McpVersionCompatibility.h"

#if MCP_HAS_MOVIE_RENDER_PIPELINE

#include "Domains/Sequence/MovieRender/McpSeqMRQCompletion.h"
#include "Domains/Sequence/MovieRender/McpSeqMRQInternal.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"

#include "HAL/FileManager.h"
#include "EngineWireSettings.h"
#include "Misc/Paths.h"
#include "MoviePipelineOutputSetting.h"
#include MCP_MOVIE_PIPELINE_CONFIG_HEADER
#include "MoviePipelineQueue.h"
#include "MovieRenderPipelineDataTypes.h"

namespace McpSequenceMovieRender {
namespace {
FString GetOutputDirectory(UMoviePipelineExecutorJob *Job) {
  FString Message, Code;
  MCP_MOVIE_PIPELINE_CONFIG_CLASS *Config = ResolveConfig(Job, Message, Code);
  UMoviePipelineOutputSetting *Output =
      Config ? Cast<UMoviePipelineOutputSetting>(Config->FindSettingByClass(
                   UMoviePipelineOutputSetting::StaticClass(), true))
             : nullptr;
  if (!Output)
    return FString();
  FString ResolvedDirectory, ValidationError;
  return ValidateRenderOutputDirectory(Output->OutputDirectory.Path,
                                       ResolvedDirectory, ValidationError)
             ? ResolvedDirectory
             : FString();
}

bool FindOutputFiles(UMoviePipelineExecutorJob *Job, TArray<FString> &OutFiles,
                     FString &OutError) {
  const FString OutputDirectory = GetOutputDirectory(Job);
  if (OutputDirectory.IsEmpty() ||
      !IFileManager::Get().DirectoryExists(*OutputDirectory))
    return true;
  const UEngineWireSettings *Settings =
      GetDefault<UEngineWireSettings>();
  const int32 MaxEntries =
      FMath::Max(1, Settings->MaxMovieRenderOutputScanFiles);
  class FBoundedOutputVisitor : public IPlatformFile::FDirectoryStatVisitor {
   public:
    FBoundedOutputVisitor(TArray<FString> &InFiles, int32 InMaxEntries)
        : Files(InFiles), MaxEntries(InMaxEntries) {}

    bool Visit(const TCHAR *Path, const FFileStatData &Stat) override {
      if (++EntriesVisited > MaxEntries) {
        bLimitExceeded = true;
        return false;
      }
      if (!Stat.bIsDirectory)
        Files.Add(Path);
      return true;
    }

    TArray<FString> &Files;
    const int32 MaxEntries;
    int32 EntriesVisited = 0;
    bool bLimitExceeded = false;
  };
  FBoundedOutputVisitor Visitor(OutFiles, MaxEntries);
  IFileManager::Get().IterateDirectoryStatRecursively(*OutputDirectory,
                                                       Visitor);
  if (Visitor.bLimitExceeded) {
    OutError = FString::Printf(
        TEXT("MRQ output discovery exceeded the configured scan limit of %d entries."),
        MaxEntries);
    return false;
  }
  return true;
}

FRenderFileSnapshot SnapshotFile(const FString &File) {
  const FFileStatData Stat = IFileManager::Get().GetStatData(*File);
  FRenderFileSnapshot Snapshot;
  if (Stat.bIsValid) {
    Snapshot.Size = Stat.FileSize;
    Snapshot.Modified = Stat.ModificationTime;
  }
  return Snapshot;
}

// The file name format as a wildcard, each {token} a *; false when a brace is left open.
bool FormatWildcard(const FString &Format, FString &OutPattern, bool &bOutHasToken) {
  int32 Cursor = 0;
  while (Cursor < Format.Len()) {
    const int32 Open = Format.Find(TEXT("{"), ESearchCase::CaseSensitive,
                                   ESearchDir::FromStart, Cursor);
    if (Open == INDEX_NONE) {
      OutPattern += Format.Mid(Cursor);
      break;
    }
    OutPattern += Format.Mid(Cursor, Open - Cursor);
    const int32 Close = Format.Find(TEXT("}"), ESearchCase::CaseSensitive,
                                    ESearchDir::FromStart, Open + 1);
    if (Close == INDEX_NONE)
      return false;
    OutPattern += TEXT("*");
    bOutHasToken = true;
    Cursor = Close + 1;
  }
  return true;
}

// A video the command-line encoder made is named by the format with its frame number tokens (and the . or _ before
// them) taken out, as the engine's RemoveFrameNumberFormatStrings does.
FString WithoutFrameNumbers(FString Format) {
  for (const TCHAR *Token : {TEXT("{frame_number_shot_rel}"), TEXT("{frame_number_rel}"), TEXT("{frame_number_shot}"),
                             TEXT("{frame_number}")})
    for (const TCHAR *Lead : {TEXT("."), TEXT("_"), TEXT("")})
      Format.ReplaceInline(*(FString(Lead) + Token), TEXT(""), ESearchCase::IgnoreCase);
  return Format;
}

bool MatchesExpectedFormat(const FString &File, const FRenderWaitState &State) {
  FString Format = FPaths::GetCleanFilename(State.ExpectedFileNameFormat);
  Format.ReplaceInline(
      TEXT("{sequence_name}"),
      *FPaths::GetBaseFilename(State.ExpectedSequencePath),
      ESearchCase::IgnoreCase);
  Format.ReplaceInline(TEXT("{job_name}"), *State.ExpectedJobName,
                       ESearchCase::IgnoreCase);
  const FString BaseName = FPaths::GetBaseFilename(File);
  if (BaseName.IsEmpty())
    return false;
  for (const FString &Candidate : {Format, WithoutFrameNumbers(Format)}) {
    FString WildcardPattern;
    bool bHasToken = false;
    if (FormatWildcard(Candidate, WildcardPattern, bHasToken) && (bHasToken || !WildcardPattern.IsEmpty()) &&
        BaseName.MatchesWildcard(WildcardPattern, ESearchCase::CaseSensitive))
      return true;
  }
  return false;
}

FString MakeOutputFileAlias(const FString &File) {
  FString RelativeFile = FPaths::ConvertRelativePathToFull(File);
  const FString SavedDirectory =
      FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir());
  if (!FPaths::MakePathRelativeTo(RelativeFile, *SavedDirectory) ||
      RelativeFile.StartsWith(TEXT(".."))) {
    return FString();
  }
  FPaths::NormalizeFilename(RelativeFile);
  return TEXT("/Saved/") + RelativeFile;
}
}

bool CaptureRenderOutputSnapshot(UMoviePipelineExecutorJob *Job,
                                 TSharedRef<FRenderWaitState> State,
                                 FString &OutMessage, FString &OutCode) {
  if (Job) {
    State->ExpectedJobName = Job->JobName;
    State->ExpectedSequencePath = Job->Sequence.ToString();
    FString Message, Code;
    if (MCP_MOVIE_PIPELINE_CONFIG_CLASS *Config =
            ResolveConfig(Job, Message, Code)) {
      if (UMoviePipelineOutputSetting *Output =
              Cast<UMoviePipelineOutputSetting>(Config->FindSettingByClass(
                  UMoviePipelineOutputSetting::StaticClass(), true))) {
        State->ExpectedFileNameFormat = Output->FileNameFormat;
      }
      State->ExpectedOutputDirectory = GetOutputDirectory(Job);
    }
  }
  TArray<FString> Files;
  if (!FindOutputFiles(Job, Files, OutMessage)) {
    OutCode = TEXT("MRQ_OUTPUT_SCAN_LIMIT_EXCEEDED");
    return false;
  }
  for (const FString &File : Files)
    State->OutputFilesBeforeStart.Add(File, SnapshotFile(File));
  return true;
}

void CaptureRenderOutputData(const FMoviePipelineOutputData &OutputData,
                             TSharedRef<FRenderWaitState> State) {
  if (!OutputData.Job ||
      OutputData.Job->JobName != State->ExpectedJobName ||
      OutputData.Job->Sequence.ToString() != State->ExpectedSequencePath)
    return;
  for (const FMoviePipelineShotOutputData &Shot : OutputData.ShotData) {
    for (const TPair<FMoviePipelinePassIdentifier,
                     FMoviePipelineRenderPassOutputData> &Pass :
         Shot.RenderPassData) {
      State->ReportedRenderPasses.Add(Pass.Key.Name);
      for (const FString &File : Pass.Value.FilePaths)
        State->ReportedOutputFiles.Add(File);
    }
  }
}

int32 AppendRenderOutputProof(UMoviePipelineExecutorJob *Job,
                              const FRenderWaitState &State,
                              TSharedPtr<FJsonObject> Result) {
  TArray<FString> Files;
  for (const FString &File : State.ReportedOutputFiles)
    if (IFileManager::Get().FileExists(*File))
      Files.Add(File);
  // The executor names the frames it wrote; a job whose encoder made a video from them and deleted them leaves none
  // of those, so the video is found on disk like any unreported output.
  if (Files.Num() > 0) {
    Result->SetStringField(TEXT("outputProof"), TEXT("executor_output_data"));
  } else {
    FString ScanError;
    if (!FindOutputFiles(Job, Files, ScanError)) {
      Result->SetStringField(TEXT("outputProof"),
                             TEXT("filesystem_scan_limit_exceeded"));
      Result->SetStringField(TEXT("outputProofErrorCode"),
                             TEXT("MRQ_OUTPUT_SCAN_LIMIT_EXCEEDED"));
      Result->SetStringField(
          TEXT("outputProofError"),
          TEXT("MRQ output discovery exceeded its configured scan limit."));
      Result->SetNumberField(TEXT("outputFileCount"), 0);
      Result->SetArrayField(TEXT("outputFiles"),
                            TArray<TSharedPtr<FJsonValue>>());
      return INDEX_NONE;
    }
    Files.RemoveAll([&State](const FString &File) {
      if (!MatchesExpectedFormat(File, State))
        return true;
      const FRenderFileSnapshot *Before =
          State.OutputFilesBeforeStart.Find(File);
      if (!Before)
        return false;
      const FRenderFileSnapshot After = SnapshotFile(File);
      return Before->Size == After.Size && Before->Modified == After.Modified;
    });
    Result->SetStringField(TEXT("outputProof"), TEXT("filesystem_metadata_delta"));
  }
  Files.Sort();
  Result->SetNumberField(TEXT("outputFileCount"), Files.Num());
  TArray<TSharedPtr<FJsonValue>> FileValues;
  const int32 MaxFiles = FMath::Min(Files.Num(), 20);
  for (int32 Index = 0; Index < MaxFiles; ++Index) {
    const FString Alias = MakeOutputFileAlias(Files[Index]);
    if (!Alias.IsEmpty())
      FileValues.Add(MakeShared<FJsonValueString>(Alias));
  }
  Result->SetArrayField(TEXT("outputFiles"), FileValues);
  TArray<FString> SortedPasses = State.ReportedRenderPasses.Array();
  SortedPasses.Sort();
  Result->SetArrayField(TEXT("renderPasses"), McpHandlerUtils::ToJsonStringArray(SortedPasses));
  if (Files.Num() > MaxFiles)
    Result->SetBoolField(TEXT("outputFilesTruncated"), true);
  return Files.Num();
}
}

#endif
