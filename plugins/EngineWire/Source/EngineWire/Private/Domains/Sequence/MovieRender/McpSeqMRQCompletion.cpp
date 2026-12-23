#include "Domains/Sequence/MovieRender/McpSeqMRQCompletion.h"

#include "Core/Compatibility/McpVersionCompatibility.h"

#if MCP_HAS_MOVIE_RENDER_PIPELINE

#include "EngineWireSettings.h"
#include "Editor.h"
#include "HAL/PlatformTime.h"
#include "MoviePipelineExecutor.h"
#include "MoviePipelineInProcessExecutor.h"
#include "MoviePipelinePIEExecutor.h"
#include "MoviePipelineQueue.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Foundation/McpCapabilityPrincipal.h"

namespace McpSequenceMovieRender {
namespace {
TWeakObjectPtr<UMoviePipelineExecutorBase> ActiveRenderStartOwner;
// The executor of the last start_render and whose call it was (McpCapabilityPrincipal::CallOwner), empty for none. Each
// start makes an executor of its own, and both outlive the call's wait: a render that goes on after its cancellation ran
// out of time is still its caller's to stop.
TWeakObjectPtr<UMoviePipelineExecutorBase> StartedExecutor;
FString StartedBy;
constexpr int32 MovieRenderTransportGraceMs = 35000;
constexpr int32 MovieRenderResponseBudgetMs = 5000;
constexpr int32 MaximumCancellationWaitMs =
    MovieRenderTransportGraceMs - MovieRenderResponseBudgetMs;

void ReleaseRenderStartOwnership(
    UMoviePipelineExecutorBase *Executor,
    TSharedRef<FRenderWaitState> State) {
  if (!State->bOwnsRenderStart)
    return;
  if (!ActiveRenderStartOwner.IsValid() ||
      ActiveRenderStartOwner.Get() == Executor) {
    ActiveRenderStartOwner.Reset();
  }
  State->bOwnsRenderStart = false;
}

void RemoveTicker(FTSTicker::FDelegateHandle &Handle) {
  if (Handle.IsValid()) {
    FTSTicker::GetCoreTicker().RemoveTicker(Handle);
    Handle = FTSTicker::FDelegateHandle();
  }
}

}

bool TryAcquireRenderStartOwnership(UMoviePipelineExecutorBase *Executor,
                                    TSharedRef<FRenderWaitState> State) {
  if (!Executor || ActiveRenderStartOwner.IsValid())
    return false;
  ActiveRenderStartOwner = Executor;
  const FMcpCapabilityPrincipal *Starter =
      McpCapabilityPrincipal::ActiveRequestPrincipal();
  StartedExecutor = Executor;
  StartedBy = Starter ? McpCapabilityPrincipal::CallOwner(*Starter) : FString();
  State->bOwnsRenderStart = true;
  return true;
}

bool MayStopRender(const FMcpCapabilityPrincipal *Caller,
                   const UMoviePipelineExecutorBase *Executor) {
  if (!Caller || !Caller->IsPathRestricted())
    return true;
  return Executor && StartedExecutor.Get() == Executor && !StartedBy.IsEmpty() &&
         StartedBy == McpCapabilityPrincipal::CallOwner(*Caller);
}

bool RequestRenderCancellation(UMoviePipelineExecutorBase *Executor) {
  if (!Executor || !Executor->IsRendering())
    return false;
  if (Cast<UMoviePipelinePIEExecutor>(Executor)) {
    if (!McpHandlerUtils::IsPlaySessionRunning())
      return false;
    GEditor->RequestEndPlayMap();
    return true;
  }
  Executor->CancelAllJobs();
  return true;
}

void DiscardPreparedRenderStart(UMoviePipelineExecutorBase *Executor,
                                TSharedRef<FRenderWaitState> State) {
  RemoveTicker(State->StartCheckHandle);
  RemoveTicker(State->TimeoutHandle);
  RemoveTicker(State->CancellationHandle);
  RemoveTicker(State->OutputPathCheckHandle);
  if (Executor && State->FinishedHandle.IsValid()) {
    Executor->OnExecutorFinished().Remove(State->FinishedHandle);
    State->FinishedHandle.Reset();
  }
  if (Executor && State->ErrorHandle.IsValid()) {
    Executor->OnExecutorErrored().Remove(State->ErrorHandle);
    State->ErrorHandle.Reset();
  }
  if (Executor && State->JobFinishedHandle.IsValid()) {
    if (UMoviePipelinePIEExecutor *Pie =
            Cast<UMoviePipelinePIEExecutor>(Executor)) {
      Pie->OnIndividualJobWorkFinished().Remove(State->JobFinishedHandle);
    } else if (UMoviePipelineInProcessExecutor *InProcess =
                   Cast<UMoviePipelineInProcessExecutor>(Executor)) {
      InProcess->OnIndividualJobFinished().Remove(State->JobFinishedHandle);
    }
    State->JobFinishedHandle.Reset();
  }
  // The enabled flags overridden for this render go back once the render is over, which may be after its call: an executor
  // still rendering (a job failed, or its cancellation ran out of time), or whose Play has yet to start, goes on to the
  // queue's next enabled job, and a job enabled again too soon would be rendered with the rest.
  const bool bGoesOn =
      Executor && !State->bExecutorFinished &&
      (Executor->IsRendering() || (GEditor && GEditor->IsPlaySessionRequestQueued()));
  if (bGoesOn)
    Executor->OnExecutorFinished().AddLambda([State](UMoviePipelineExecutorBase *, bool) {
      RestoreJobEnabledStates(State->OnlyJobPreviousEnabled);
    });
  else
    RestoreJobEnabledStates(State->OnlyJobPreviousEnabled);
  ReleaseRenderStartOwnership(Executor, State);
}

void RestoreJobEnabledStates(
    TArray<TPair<TWeakObjectPtr<UMoviePipelineExecutorJob>, bool>> &Previous) {
  for (const TPair<TWeakObjectPtr<UMoviePipelineExecutorJob>, bool> &Prev :
       Previous) {
    if (Prev.Key.IsValid()) {
      Prev.Key->SetIsEnabled(Prev.Value);
    }
  }
  Previous.Reset();
}

void CancelStartRender(UMoviePipelineExecutorBase *Executor,
                       TSharedRef<FRenderWaitState> State) {
  if (State->bCompleted)
    return;
  State->bClientDisconnected = true;
  State->bCancellationRequested = true;
  RemoveTicker(State->TimeoutHandle);
  if (!Executor || !Executor->IsRendering()) {
    State->bCompleted = true;
    DiscardPreparedRenderStart(Executor, State);
    return;
  }
  State->bCancellationDispatched =
      RequestRenderCancellation(Executor);
  if (!State->CancellationHandle.IsValid()) {
    TWeakObjectPtr<UMoviePipelineExecutorBase> WeakExecutor(Executor);
    State->CancellationHandle = FTSTicker::GetCoreTicker().AddTicker(
        FTickerDelegate::CreateLambda(
            [State, WeakExecutor](float) {
              if (State->bCompleted)
                return false;
              UMoviePipelineExecutorBase *CurrentExecutor =
                  WeakExecutor.Get();
              if (!CurrentExecutor || !CurrentExecutor->IsRendering()) {
                State->bCompleted = true;
                DiscardPreparedRenderStart(CurrentExecutor, State);
                return false;
              }
              if (!State->bCancellationDispatched) {
                State->bCancellationDispatched =
                    RequestRenderCancellation(CurrentExecutor);
              }
              return true;
            }),
        0.0f);
  }
}

void BeginTimedOutRenderCancellation(
    TSharedRef<FRenderWaitState> State,
    TWeakObjectPtr<UEngineWireSubsystem> WeakSubsystem,
    TWeakObjectPtr<UMoviePipelineExecutorBase> WeakExecutor,
    TWeakObjectPtr<UMoviePipelineExecutorJob> WeakJob,
    TWeakObjectPtr<UMoviePipelineQueue> WeakQueue, FString RequestId,
    TSharedPtr<FMcpBridgeWebSocket> Socket) {
  if (State->bCompleted || State->bTimedOut)
    return;
  State->bTimedOut = true;
  State->bCancellationRequested = true;
  const UEngineWireSettings *Settings =
      GetDefault<UEngineWireSettings>();
  const int32 ConfiguredCancellationWaitMs =
      Settings->MaxMovieRenderCancellationWaitMs;
  const double CancellationWaitSeconds =
      FMath::Clamp(ConfiguredCancellationWaitMs, 1,
                   MaximumCancellationWaitMs) /
      1000.0;
  State->CancellationDeadlineSeconds =
      FPlatformTime::Seconds() + CancellationWaitSeconds;
  RemoveTicker(State->TimeoutHandle);
  State->CancellationHandle = FTSTicker::GetCoreTicker().AddTicker(
      FTickerDelegate::CreateLambda(
          [State, WeakSubsystem, WeakExecutor, WeakJob, WeakQueue, RequestId,
           Socket](float) {
            if (State->bCompleted)
              return false;
            UMoviePipelineExecutorBase *Executor = WeakExecutor.Get();
            State->bCancellationDeadlineExpired =
                Executor && Executor->IsRendering() &&
                FPlatformTime::Seconds() >= State->CancellationDeadlineSeconds;
            // A render that ignores the cancel (one whose game loaded another level lost its world and
            // hangs) kept the queue busy until the editor closed: its Play In Editor session is ended.
            if (State->bCancellationDeadlineExpired && Cast<UMoviePipelinePIEExecutor>(Executor) &&
                McpHandlerUtils::IsPlaySessionRunning())
              GEditor->RequestEndPlayMap();
            if (!Executor || !Executor->IsRendering() ||
                State->bCancellationDeadlineExpired) {
              SendStartRenderCompletion(
                  State, WeakSubsystem, WeakExecutor, WeakJob, WeakQueue,
                  RequestId, Socket, false, true);
              return false;
            }
            if (!State->bCancellationDispatched) {
              State->bCancellationDispatched =
                  RequestRenderCancellation(Executor);
              return !State->bCompleted;
            }
            return true;
          }),
      0.0f);
}

}

#endif
