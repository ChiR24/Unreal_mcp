#include "Domains/Sequence/MovieRender/McpSeqMRQExecutor.h"

#if MCP_HAS_MOVIE_RENDER_PIPELINE

#include "Domains/Sequence/MovieRender/McpSeqMRQCompletion.h"
#include "EngineWireSettings.h"
#include "MoviePipelineEditorBlueprintLibrary.h"
#include "MoviePipelineExecutor.h"
#include "MoviePipelineInProcessExecutor.h"
#include "MoviePipelinePIEExecutor.h"
#include "MoviePipelineQueue.h"
#include "MovieRenderPipelineSettings.h"

namespace McpSequenceMovieRender {
namespace {
bool ValidateExecutorClassAllowlist(const FString &ExecutorClassPath,
                                    FString &OutMessage,
                                    FString &OutCode) {
  const UEngineWireSettings *BridgeSettings =
      GetDefault<UEngineWireSettings>();
  const bool bAllowlisted =
      BridgeSettings &&
      BridgeSettings->MovieRenderExecutorClassAllowlist.ContainsByPredicate(
          [&ExecutorClassPath](const FString &AllowedClass) {
            return ExecutorClassPath.Equals(
                AllowedClass.TrimStartAndEnd(), ESearchCase::CaseSensitive);
          });
  if (bAllowlisted)
    return true;
  OutMessage = FString::Printf(
      TEXT("MRQ executor class is not allowlisted: %s"),
      *ExecutorClassPath);
  OutCode = TEXT("MRQ_EXECUTOR_NOT_ALLOWED");
  return false;
}
}

TSubclassOf<UMoviePipelineExecutorBase> ResolveExecutorClass(
    const TSharedPtr<FJsonObject> &Payload, FString &OutMessage,
    FString &OutCode) {
  FString ExecutorClassPath;
  Payload->TryGetStringField(TEXT("executorClass"), ExecutorClassPath);
  if (!ExecutorClassPath.IsEmpty()) {
    if (!ValidateExecutorClassAllowlist(ExecutorClassPath, OutMessage,
                                        OutCode))
      return nullptr;
    UClass *Loaded =
        LoadClass<UMoviePipelineExecutorBase>(nullptr, *ExecutorClassPath);
    // The in-process executor renders in the game world of a -game process: in the editor it finds no world, so
    // OpenLevel goes nowhere and the job never starts while the queue stays busy until its timeout.
    if (Loaded && GIsEditor && Loaded->IsChildOf(UMoviePipelineInProcessExecutor::StaticClass())) {
      OutMessage = FString::Printf(
          TEXT("%s renders inside a game process (-game with -MoviePipelineConfig), not the editor; leave executorClass "
               "out for the editor's Play In Editor executor."),
          *ExecutorClassPath);
      OutCode = TEXT("MRQ_EXECUTOR_NEEDS_GAME");
      return nullptr;
    }
    if (Loaded && Loaded->IsChildOf(UMoviePipelineExecutorBase::StaticClass()))
      return Loaded;
    OutMessage =
        FString::Printf(TEXT("MRQ executor class not found: %s"),
                        *ExecutorClassPath);
    OutCode = TEXT("MRQ_EXECUTOR_UNAVAILABLE");
    return nullptr;
  }

  const UMovieRenderPipelineProjectSettings *Settings =
      GetDefault<UMovieRenderPipelineProjectSettings>();
  TSubclassOf<UMoviePipelineExecutorBase> DefaultExecutor =
      Settings->DefaultLocalExecutor.TryLoadClass<UMoviePipelineExecutorBase>();
  if (DefaultExecutor &&
      ValidateExecutorClassAllowlist(DefaultExecutor->GetPathName(),
                                     OutMessage, OutCode))
    return DefaultExecutor;
  if (DefaultExecutor)
    return nullptr;
  OutMessage = TEXT("Default Movie Render Queue local executor is unavailable.");
  OutCode = TEXT("MRQ_EXECUTOR_UNAVAILABLE");
  return nullptr;
}

void AttachOutputCapture(UMoviePipelineExecutorBase *Executor,
                         TSharedRef<FRenderWaitState> State) {
  const auto Capture = [State](FMoviePipelineOutputData OutputData) {
    CaptureRenderOutputData(OutputData, State);
  };
  if (UMoviePipelinePIEExecutor *Pie =
          Cast<UMoviePipelinePIEExecutor>(Executor)) {
    State->JobFinishedHandle =
        Pie->OnIndividualJobWorkFinished().AddLambda(Capture);
  } else if (UMoviePipelineInProcessExecutor *InProcess =
                 Cast<UMoviePipelineInProcessExecutor>(Executor)) {
    State->JobFinishedHandle =
        InProcess->OnIndividualJobFinished().AddLambda(Capture);
  }
}

bool PrepareExecutor(UMoviePipelineExecutorBase *Executor,
                     UMoviePipelineQueue *Queue, bool bUseCurrentLevel,
                     FString &OutMessage, FString &OutCode) {
  if (bUseCurrentLevel) {
    if (UMoviePipelineInProcessExecutor *InProcessExecutor =
            Cast<UMoviePipelineInProcessExecutor>(Executor)) {
      InProcessExecutor->bUseCurrentLevel = true;
    }
  }
  // Play In Editor plays the editor's level as it is. A job whose map was never saved (a /Temp level) is one it quietly
  // finishes without starting unless it is allowed: allowed when the caller asked for the current level, else refused.
  UMoviePipelinePIEExecutor *Pie = Cast<UMoviePipelinePIEExecutor>(Executor);
  if (!Pie)
    return true;
  TArray<UMoviePipelineExecutorJob *> Enabled;
  for (UMoviePipelineExecutorJob *QueuedJob : Queue->GetJobs())
    if (QueuedJob && QueuedJob->IsEnabled())
      Enabled.Add(QueuedJob);
  if (UMoviePipelineEditorBlueprintLibrary::IsMapValidForRemoteRender(Enabled))
    return true;
#if MCP_HAS_MRQ_PIE_ALLOW_UNSAVED_LEVELS
  if (bUseCurrentLevel) {
    Pie->SetAllowUsingUnsavedLevels(true);
    return true;
  }
#endif
  OutMessage = TEXT("A job's map has never been saved, and Play In Editor renders only a saved map")
#if MCP_HAS_MRQ_PIE_ALLOW_UNSAVED_LEVELS
      TEXT(" unless useCurrentLevel is true (the level open now, unsaved as it is)")
#endif
      TEXT(": save the level (manage_level save_as) and point the job at it.");
  OutCode = TEXT("MRQ_MAP_UNSAVED");
  return false;
}
}

#endif
