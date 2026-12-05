#include "Domains/Sequence/MovieRender/McpSeqMRQExecutor.h"

#if MCP_HAS_MOVIE_RENDER_PIPELINE

#include "Domains/Sequence/MovieRender/McpSeqMRQCompletion.h"
#include "EngineWireSettings.h"
#include "MoviePipelineExecutor.h"
#include "MoviePipelineInProcessExecutor.h"
#include "MoviePipelinePIEExecutor.h"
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
}

#endif
