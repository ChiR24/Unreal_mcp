#include "Core/Compatibility/McpVersionCompatibility.h"

#if MCP_HAS_MOVIE_RENDER_PIPELINE

#include "Domains/Sequence/MovieRender/McpSeqMRQCompletion.h"

#include "Domains/Sequence/MovieRender/McpSeqMRQInternal.h"

#include "EngineWireSubsystem.h"
#include "MoviePipelineExecutor.h"
#include "MoviePipelineQueue.h"

namespace McpSequenceMovieRender {
namespace {
TSharedPtr<FJsonObject> BuildRenderResult(
    UMoviePipelineExecutorBase *Executor, UMoviePipelineExecutorJob *Job,
    UMoviePipelineQueue *Queue, bool bCompleted, bool bRenderSucceeded,
    bool bTimedOut, const FRenderWaitState &State, int32 &OutFileCount) {
  TSharedPtr<FJsonObject> Result = BuildJobResult(Job, Queue);
  if (Executor) {
    Result->SetStringField(TEXT("executorClass"),
                           Executor->GetClass()->GetPathName());
  }
  Result->SetBoolField(TEXT("renderCompleted"), bCompleted);
  Result->SetBoolField(TEXT("renderSucceeded"), bRenderSucceeded);
  Result->SetBoolField(TEXT("timedOut"), bTimedOut);
  OutFileCount = 0;
  if (State.bOutputPathInvalidated) {
    Result->SetStringField(TEXT("outputProof"),
                           TEXT("path_revalidation_failed"));
    Result->SetNumberField(TEXT("outputFileCount"), 0);
    Result->SetArrayField(TEXT("outputFiles"),
                          TArray<TSharedPtr<FJsonValue>>());
  } else {
    OutFileCount = AppendRenderOutputProof(Job, State, Result);
  }
  return Result;
}
}

void SendStartRenderCompletion(
    TSharedRef<FRenderWaitState> State,
    TWeakObjectPtr<UEngineWireSubsystem> WeakSubsystem,
    TWeakObjectPtr<UMoviePipelineExecutorBase> WeakExecutor,
    TWeakObjectPtr<UMoviePipelineExecutorJob> WeakJob,
    TWeakObjectPtr<UMoviePipelineQueue> WeakQueue, FString RequestId,
    TSharedPtr<FMcpBridgeWebSocket> Socket, bool bSuccess, bool bTimedOut) {
  if (State->bCompleted) {
    return;
  }
  UMoviePipelineExecutorBase *Executor = WeakExecutor.Get();
  if (State->bClientDisconnected) {
    if (Executor && Executor->IsRendering()) {
      return;
    }
    State->bCompleted = true;
    DiscardPreparedRenderStart(Executor, State);
    return;
  }
  if (State->bTimedOut && Executor && Executor->IsRendering() &&
      !State->bCancellationDeadlineExpired) {
    return;
  }

  const bool bWasTimedOut = bTimedOut || State->bTimedOut;
  State->bCompleted = true;
  const bool bRenderStillActive = Executor && Executor->IsRendering();
  UEngineWireSubsystem *Subsystem = WeakSubsystem.Get();
  if (!Subsystem) {
    DiscardPreparedRenderStart(Executor, State);
    return;
  }
  // The teardown (the enabled flags onlyJob overrode) and the reply inside the request's brackets: from the executor's
  // delegates and core tickers they ran outside them, without the caller's principal or a journal entry.
  Subsystem->RunLatentReply(RequestId, TEXT("manage_sequence start_render"), [Subsystem, State, WeakExecutor, WeakJob, WeakQueue, RequestId,
                                                                              Socket, bSuccess, bWasTimedOut, bRenderStillActive]() {
    DiscardPreparedRenderStart(WeakExecutor.Get(), State);

    bool bFinalSuccess = bSuccess && !State->bHadFatalError;
    int32 OutputFileCount = 0;
    TSharedPtr<FJsonObject> Result =
        BuildRenderResult(WeakExecutor.Get(), WeakJob.Get(), WeakQueue.Get(), !bWasTimedOut,
                          bFinalSuccess, bWasTimedOut, *State, OutputFileCount);
    if (State->bOutputPathInvalidated) {
      Result->SetBoolField(TEXT("renderSucceeded"), false);
      Result->SetStringField(TEXT("outputPathValidationError"),
                             State->OutputPathValidationError);
      Subsystem->SendAutomationResponse(
          Socket, RequestId, false,
          TEXT("Movie Render Queue output path changed during rendering."),
          Result, TEXT("MRQ_OUTPUT_PATH_CHANGED"));
      return;
    }
    if (OutputFileCount == INDEX_NONE) {
      Result->SetBoolField(TEXT("renderSucceeded"), false);
      Subsystem->SendAutomationResponse(
          Socket, RequestId, false,
          TEXT("MRQ output discovery exceeded its configured scan limit."), Result,
          TEXT("MRQ_OUTPUT_SCAN_LIMIT_EXCEEDED"));
      return;
    }

    if (!bWasTimedOut && bFinalSuccess && OutputFileCount <= 0) {
      bFinalSuccess = false;
      Result->SetBoolField(TEXT("renderSucceeded"), false);
      Result->SetStringField(
          TEXT("failureReason"),
          TEXT("Movie Render Queue completed without producing output files."));
    }
    Result->SetNumberField(TEXT("fatalErrorCount"), State->FatalErrorCount);
    if (State->bHadFatalError) {
      Result->SetStringField(TEXT("fatalError"), State->LastFatalError);
    }
    if (bWasTimedOut) {
      Result->SetBoolField(TEXT("cancellationRequested"),
                           State->bCancellationRequested);
      Result->SetBoolField(TEXT("cancellationCompleted"), !bRenderStillActive);
      Result->SetBoolField(TEXT("cancellationDeadlineExpired"),
                           State->bCancellationDeadlineExpired);
      Result->SetBoolField(TEXT("renderContinuesAsynchronously"),
                           bRenderStillActive);
      Subsystem->SendAutomationResponse(
          Socket, RequestId, false,
          bRenderStillActive
              ? TEXT("Movie Render Queue render timed out; cancellation did not settle before the configured deadline.")
              : TEXT("Movie Render Queue render timed out and cancellation completed."),
          Result, TEXT("MRQ_RENDER_TIMEOUT"));
      return;
    }

    if (bFinalSuccess) {
      Subsystem->SendAutomationResponse(Socket, RequestId, true,
                                        TEXT("Movie Render Queue render completed."), Result);
      return;
    }
    // A render that succeeded without a fatal error but proved no files.
    const bool bProducedNoOutput = bSuccess && !State->bHadFatalError;
    Subsystem->SendAutomationResponse(
        Socket, RequestId, false,
        bProducedNoOutput ? TEXT("Movie Render Queue render produced no output files.")
                          : TEXT("Movie Render Queue render failed."),
        Result, bProducedNoOutput ? TEXT("MRQ_RENDER_NO_OUTPUT") : TEXT("MRQ_RENDER_FAILED"));
  });
}

}

#endif
