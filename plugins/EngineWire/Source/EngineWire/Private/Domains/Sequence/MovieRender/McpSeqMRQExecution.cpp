#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/Sequence/MovieRender/McpSeqMRQ.h"
#include "EngineWireSubsystem.h"

#if MCP_HAS_MOVIE_RENDER_PIPELINE

#include "Domains/Sequence/MovieRender/McpSeqMRQCompletion.h"
#include "Domains/Sequence/MovieRender/McpSeqMRQExecutor.h"
#include "Domains/Sequence/MovieRender/McpSeqMRQInternal.h"
#include "Misc/App.h"
#include "Domains/Sequence/MovieRender/McpSeqMRQResourceLimits.h"

#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Misc/ScopeExit.h"
#include "MoviePipelineExecutor.h"
#include "MoviePipelineEditorBlueprintLibrary.h"
#include "MoviePipelineInProcessExecutor.h"
#include "MoviePipelinePIEExecutor.h"
#include "MoviePipelineQueue.h"
#include "MoviePipelineQueueSubsystem.h"

namespace McpSequenceMovieRender {

bool HandleQueueRender(UEngineWireSubsystem *Subsystem,
                       const FString &RequestId,
                       const TSharedPtr<FJsonObject> &Payload,
                       TSharedPtr<FMcpBridgeWebSocket> Socket) {
  FString Message, Code;
  UMoviePipelineQueue *Queue = nullptr;
  UMoviePipelineExecutorJob *Job =
      ResolveRequestJob(Subsystem, RequestId, Socket, Payload, Queue);
  if (!Job)
    return true;
  const bool bUseCurrentLevel =
      GetJsonBoolField(Payload, TEXT("useCurrentLevel"), false);
  if (!ValidateJobForExecution(Job, bUseCurrentLevel, Message, Code))
    return SendError(Subsystem, RequestId, Socket, Message, Code), true;
  const bool bOnlyJob =
      GetJsonBoolField(Payload, TEXT("onlyJob"), false);
  struct FJobState {
    UMoviePipelineExecutorJob *Job = nullptr;
    bool bEnabled = false;
    bool bConsumed = false;
  };
  TArray<FJobState> PreviousStates;
  PreviousStates.Reserve(Queue->GetJobs().Num());
  for (UMoviePipelineExecutorJob *QueuedJob : Queue->GetJobs()) {
    if (QueuedJob)
      PreviousStates.Add(
          {QueuedJob, QueuedJob->IsEnabled(), QueuedJob->IsConsumed()});
  }
  if (bOnlyJob) {
    for (UMoviePipelineExecutorJob *Other : Queue->GetJobs())
      if (Other)
        Other->SetIsEnabled(Other == Job);
  } else {
    Job->SetIsEnabled(true);
  }
  Job->SetConsumed(false);
  if (!ValidateQueueResourceLimits(Queue, Message, Code)) {
    for (const FJobState &Previous : PreviousStates) {
      if (Previous.Job) {
        Previous.Job->SetIsEnabled(Previous.bEnabled);
        Previous.Job->SetConsumed(Previous.bConsumed);
      }
    }
    return SendError(Subsystem, RequestId, Socket, Message, Code), true;
  }
  MCP_SET_MOVIE_PIPELINE_QUEUE_DIRTY(Queue, true);
  Subsystem->SendAutomationResponse(Socket, RequestId, true,
                                    TEXT("MRQ job queued."),
                                    BuildJobResult(Job, Queue));
  return true;
}

bool HandleStartRender(UEngineWireSubsystem *Subsystem,
                       const FString &RequestId,
                       const TSharedPtr<FJsonObject> &Payload,
                       TSharedPtr<FMcpBridgeWebSocket> Socket) {
  FString Message, Code;
  UMoviePipelineQueueSubsystem *QueueSubsystem =
      GetQueueSubsystem(Message, Code);
  if (!QueueSubsystem)
    return SendError(Subsystem, RequestId, Socket, Message, Code), true;
  if (QueueSubsystem->GetActiveExecutor() || QueueSubsystem->IsRendering())
    return SendError(Subsystem, RequestId, Socket,
                     TEXT("Movie Render Queue is already rendering."),
                     TEXT("MRQ_ALREADY_RENDERING")),
           true;
  // Without a renderer (-nullrhi) MRQ starts Play, fails its own FApp::CanEverRender ensure and the call waited out
  // its timeout while the queue stayed locked; refused before anything starts.
  if (!FApp::CanEverRender())
    return SendError(Subsystem, RequestId, Socket,
                     TEXT("This editor has no renderer (-nullrhi): render from an editor that renders. Nothing was started."),
                     TEXT("NO_RENDERER")),
           true;
  UMoviePipelineQueue *Queue = QueueSubsystem->GetQueue();
  if (!Queue || Queue->GetJobs().Num() == 0)
    return SendError(Subsystem, RequestId, Socket,
                     TEXT("Movie Render Queue has no jobs to render."),
                     TEXT("MRQ_QUEUE_EMPTY")),
           true;
  UMoviePipelineExecutorJob *Job =
      ResolveJob(Payload, Queue, Message, Code);
  if (!Job)
    return SendError(Subsystem, RequestId, Socket, Message, Code), true;
  // `onlyJob` was read by the queue variant and ignored here, so starting a
  // render with onlyJob:true still ran every enabled job in the queue -- the
  // log shows "starting job [3/3] ... finished 3 jobs" and stale jobs re-render
  // over their old output. The flag now means the same thing on both variants,
  // and it enables the named job rather than refusing one the caller just
  // singled out.
  // The toggles are a per-render override, not an edit to the queue asset:
  // undone by the scope guard if the start fails, and by the render teardown
  // (DiscardPreparedRenderStart) once the job has run.
  TArray<TPair<TWeakObjectPtr<UMoviePipelineExecutorJob>, bool>> OnlyJobPrevious;
  if (GetJsonBoolField(Payload, TEXT("onlyJob"), false)) {
    for (UMoviePipelineExecutorJob *Other : Queue->GetJobs())
      if (Other) {
        OnlyJobPrevious.Emplace(Other, Other->IsEnabled());
        Other->SetIsEnabled(Other == Job);
      }
    Job->SetConsumed(false);
  }
  // Empty once moved into the wait state below, so a started render is left
  // to the teardown and only a failed start is undone here.
  ON_SCOPE_EXIT { RestoreJobEnabledStates(OnlyJobPrevious); };
  if (!Job->IsEnabled())
    return SendError(Subsystem, RequestId, Socket,
                     TEXT("Selected Movie Render Queue job is not queued."),
                     TEXT("MRQ_JOB_NOT_QUEUED")),
           true;
  const bool bUseCurrentLevel =
      GetJsonBoolField(Payload, TEXT("useCurrentLevel"), false);
  for (UMoviePipelineExecutorJob *QueuedJob : Queue->GetJobs()) {
    if (QueuedJob && QueuedJob->IsEnabled() &&
        !ValidateJobForExecution(QueuedJob, bUseCurrentLevel, Message, Code))
      return SendError(Subsystem, RequestId, Socket, Message, Code), true;
  }
  if (!ValidateQueueResourceLimits(Queue, Message, Code))
    return SendError(Subsystem, RequestId, Socket, Message, Code), true;
  TSubclassOf<UMoviePipelineExecutorBase> ExecutorClass =
      ResolveExecutorClass(Payload, Message, Code);
  if (!ExecutorClass)
    return SendError(Subsystem, RequestId, Socket, Message, Code), true;
  double TimeoutMs = 300000.0;
  Payload->TryGetNumberField(TEXT("renderTimeoutMs"), TimeoutMs);
  if (!ValidateRenderTimeoutResourceLimit(TimeoutMs, Message, Code))
    return SendError(Subsystem, RequestId, Socket, Message, Code), true;
  UMoviePipelineExecutorBase *Executor =
      NewObject<UMoviePipelineExecutorBase>(QueueSubsystem, ExecutorClass);
  if (!Executor)
    return SendError(Subsystem, RequestId, Socket,
                     TEXT("Movie Render Queue failed to allocate executor."),
                     TEXT("MRQ_START_FAILED")),
           true;
  if (bUseCurrentLevel) {
    if (UMoviePipelineInProcessExecutor *InProcessExecutor =
            Cast<UMoviePipelineInProcessExecutor>(Executor)) {
      InProcessExecutor->bUseCurrentLevel = true;
    }
  }
  // Play In Editor plays the editor's level as it is. A job whose map was never saved (a /Temp level) is one it quietly
  // finishes without starting unless it is allowed: allowed when the caller asked for the current level, else refused.
  if (UMoviePipelinePIEExecutor *Pie = Cast<UMoviePipelinePIEExecutor>(Executor)) {
    TArray<UMoviePipelineExecutorJob *> Enabled;
    for (UMoviePipelineExecutorJob *QueuedJob : Queue->GetJobs())
      if (QueuedJob && QueuedJob->IsEnabled())
        Enabled.Add(QueuedJob);
    if (!UMoviePipelineEditorBlueprintLibrary::IsMapValidForRemoteRender(Enabled)) {
#if MCP_HAS_MRQ_PIE_ALLOW_UNSAVED_LEVELS
      if (bUseCurrentLevel) {
        Pie->SetAllowUsingUnsavedLevels(true);
      } else
#endif
      {
        Executor->MarkAsGarbage();
        return SendError(Subsystem, RequestId, Socket,
                         TEXT("A job's map has never been saved, and Play In Editor renders only a saved map")
#if MCP_HAS_MRQ_PIE_ALLOW_UNSAVED_LEVELS
                         TEXT(" unless useCurrentLevel is true (the level open now, unsaved as it is)")
#endif
                         TEXT(": save the level (manage_level save_as) and point the job at it."),
                         TEXT("MRQ_MAP_UNSAVED")),
               true;
      }
    }
  }
  TWeakObjectPtr<UEngineWireSubsystem> WeakSubsystem(Subsystem);
  TWeakObjectPtr<UMoviePipelineExecutorBase> WeakExecutor(Executor);
  TWeakObjectPtr<UMoviePipelineExecutorJob> WeakJob(Job);
  TWeakObjectPtr<UMoviePipelineQueue> WeakQueue(Queue);
  TWeakObjectPtr<UMoviePipelineQueueSubsystem> WeakQueueSubsystem(
      QueueSubsystem);
  TSharedRef<FRenderWaitState> State = MakeShared<FRenderWaitState>();
  if (!CaptureRenderOutputSnapshot(Job, State, Message, Code))
    return SendError(Subsystem, RequestId, Socket, Message, Code), true;
  if (!TryAcquireRenderStartOwnership(Executor, State))
    return SendError(Subsystem, RequestId, Socket,
                     TEXT("Movie Render Queue is already starting a render."),
                     TEXT("MRQ_ALREADY_RENDERING")),
           true;
  AttachOutputCapture(Executor, State);
  State->ErrorHandle = Executor->OnExecutorErrored().AddLambda(
      [State, WeakSubsystem, WeakExecutor, WeakJob, WeakQueue, RequestId,
       Socket](UMoviePipelineExecutorBase *, UMoviePipeline *, bool bIsFatal,
               FText ErrorText) {
        if (!bIsFatal)
          return;
        State->bHadFatalError = true;
        ++State->FatalErrorCount;
        State->LastFatalError =
            TEXT("Movie Render Queue reported a fatal executor error.");
        if (State->bTimedOut)
          return;
        SendStartRenderCompletion(State, WeakSubsystem, WeakExecutor, WeakJob,
                                  WeakQueue, RequestId, Socket, false, false);
      });
  State->FinishedHandle = Executor->OnExecutorFinished().AddLambda(
      [State, WeakSubsystem, WeakExecutor, WeakJob, WeakQueue, RequestId,
       Socket](UMoviePipelineExecutorBase *, bool bSuccess) {
        SendStartRenderCompletion(State, WeakSubsystem, WeakExecutor, WeakJob,
                                  WeakQueue, RequestId, Socket, bSuccess,
                                  State->bTimedOut);
      });
  const float TimeoutSeconds =
      static_cast<float>(FMath::Max(TimeoutMs / 1000.0, 0.001));
  State->TimeoutHandle = FTSTicker::GetCoreTicker().AddTicker(
      FTickerDelegate::CreateLambda(
          [State, WeakSubsystem, WeakExecutor, WeakJob, WeakQueue, RequestId,
           Socket](float) {
            BeginTimedOutRenderCancellation(
                State, WeakSubsystem, WeakExecutor, WeakJob, WeakQueue,
                RequestId, Socket);
            return false;
          }),
      TimeoutSeconds);
  if (!Subsystem->RegisterAutomationRequestCancellation(
          RequestId,
          [State, WeakExecutor]()
          {
            CancelStartRender(WeakExecutor.Get(), State);
          }))
  {
    CancelStartRender(Executor, State);
    return true;
  }
  for (UMoviePipelineExecutorJob *QueuedJob : Queue->GetJobs()) {
    if (QueuedJob && QueuedJob->IsEnabled() &&
        !ValidateJobForExecution(QueuedJob, bUseCurrentLevel, Message, Code)) {
      DiscardPreparedRenderStart(Executor, State);
      return SendError(Subsystem, RequestId, Socket, Message, Code), true;
    }
  }
  // From here the teardown owns the restore.
  State->OnlyJobPreviousEnabled = MoveTemp(OnlyJobPrevious);
  QueueSubsystem->RenderQueueWithExecutorInstance(Executor);
  State->OutputPathCheckHandle = FTSTicker::GetCoreTicker().AddTicker(
      FTickerDelegate::CreateLambda(
          [State, WeakExecutor](float) {
            if (State->bCompleted)
              return false;
            FString ResolvedDirectory;
            FString ValidationError;
            if (!ValidateRenderOutputDirectory(
                    State->ExpectedOutputDirectory, ResolvedDirectory,
                    ValidationError) ||
                ResolvedDirectory != State->ExpectedOutputDirectory) {
              State->bOutputPathInvalidated = true;
              State->OutputPathValidationError =
                  ValidationError.IsEmpty()
                      ? TEXT("The render output path changed after validation.")
                      : ValidationError;
              State->bCancellationRequested = true;
              State->bCancellationDispatched =
                  RequestRenderCancellation(WeakExecutor.Get());
            }
            return !State->bCompleted;
          }),
      0.1f);
  if (!State->bCompleted) {
    State->StartCheckHandle = FTSTicker::GetCoreTicker().AddTicker(
        FTickerDelegate::CreateLambda(
            [State, WeakSubsystem, WeakExecutor, WeakJob, WeakQueue,
             WeakQueueSubsystem, RequestId, Socket](float) {
              if (State->bCompleted)
                return false;
              UMoviePipelineExecutorBase *CurrentExecutor = WeakExecutor.Get();
              UMoviePipelineQueueSubsystem *CurrentQueueSubsystem =
                  WeakQueueSubsystem.Get();
              const bool bStillOwnsExecutor =
                  CurrentExecutor && CurrentQueueSubsystem &&
                  CurrentQueueSubsystem->GetActiveExecutor() == CurrentExecutor;
              if (!bStillOwnsExecutor) {
                SendStartRenderCompletion(
                    State, WeakSubsystem, WeakExecutor, WeakJob, WeakQueue,
                    RequestId, Socket, false, State->bTimedOut);
                return false;
              }
              return !CurrentExecutor->IsRendering();
            }),
        2.0f);
  }
  return true;
}
}

#endif
