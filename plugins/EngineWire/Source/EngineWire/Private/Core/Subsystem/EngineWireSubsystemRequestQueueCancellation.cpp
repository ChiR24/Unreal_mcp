#include "EngineWireSubsystem.h"

#include "Core/Requests/McpInflightLedger.h"
#include "Core/Security/McpPrequeueGate.h"

#include "Async/Async.h"
#include "HAL/PlatformProcess.h"

// ADVISORY cancellation (NOT a hard abort): this removes a queued request before
// it runs and records a cancel marker for in-flight requests, but it CANNOT
// interrupt an already-dispatched editor operation. A queued request is dropped;
// an in-flight request keeps executing until it completes, and only its late
// response is suppressed by the transports (never aborted here).
bool UEngineWireSubsystem::CancelAutomationRequest(
    const FString& RequestId)
{
    return CancelAutomationRequests({RequestId});
}

bool UEngineWireSubsystem::CancelAutomationRequests(
    const TArray<FString>& RequestIds)
{
    if (RequestIds.IsEmpty())
    {
        return false;
    }

    const TSet<FString> UniqueRequestIds(RequestIds);
    int32 RemovedCount = 0;
    bool bNeedsExecutionBarrier = false; // only this thread touches it
    {
        FScopeLock Lock(&PendingAutomationRequestsMutex);
        RemovedCount = PendingAutomationRequests.RemoveAll(
            [&UniqueRequestIds](const FPendingAutomationRequest& Request)
            {
                // Dropped before it ran, it never replies: its caller is forgotten here.
                const bool bDrop = UniqueRequestIds.Contains(Request.RequestId);
                if (bDrop) { McpPrequeueGate::ForgetRequestPrincipal(Request.RequestId); }
                return bDrop;
            });
        for (const FString& RequestId : UniqueRequestIds)
        {
            const bool bWasInFlight =
                InFlightAutomationRequestIds.Contains(RequestId);
            const bool bWasActive =
                ActiveAutomationRequestIds.Contains(RequestId);
            if (bWasInFlight || bWasActive)
            {
                // Advisory for in-flight/active requests: we record a cancel
                // marker (CanceledAutomationRequestIds) and take the execution
                // barrier so the queue observes it, but the editor operation
                // already dispatched on the game thread keeps running to
                // completion. The transports suppress the resulting late
                // response. We do NOT stop the in-flight editor work.
                bNeedsExecutionBarrier = true;
            }
            if (bWasInFlight)
            {
                CanceledAutomationRequestIds.Add(RequestId);
            }
        }
    }

    // Acquire the execution mutex as a barrier to ensure ProcessPendingAutomationRequests
    // observes the cancellation flags above before it begins processing the next request.
    if (bNeedsExecutionBarrier)
    {
        FScopeLock ExecutionLock(&AutomationRequestExecutionMutex);
    }

    TArray<TFunction<void()>> CancellationCallbacks;
    TArray<FString> CallbackRequestIds; // one per callback: its claim is dropped once its stop has run
    {
        // Second critical section: extracts cancellation callbacks and cleans
        // up the CanceledAutomationRequestIds set once the request is no
        // longer in-flight or active. This block is intentionally separate
        // from the first one because:
        //   1. The execution-barrier mutex (AutomationRequestExecutionMutex)
        //      must be acquired BETWEEN the two blocks — holding both the
        //      request mutex and the execution mutex at once would defeat
        //      the barrier's purpose.
        //   2. The callbacks returned from RemoveAndCopyValue are invoked
        //      OUTSIDE this block (see the for-loop below). Holding the
        //      request mutex while invoking a callback that re-enters the
        //      queue (e.g. to clear cancellation state) would deadlock.
        FScopeLock Lock(&PendingAutomationRequestsMutex);
        for (const FString& RequestId : UniqueRequestIds)
        {
            TFunction<void()> CancellationCallback;
            if (AutomationRequestCancellationCallbacks.RemoveAndCopyValue(
                    RequestId, CancellationCallback))
            {
                CancellationCallbacks.Add(MoveTemp(CancellationCallback));
                CallbackRequestIds.Add(RequestId);
            }
            if (!InFlightAutomationRequestIds.Contains(RequestId) &&
                !ActiveAutomationRequestIds.Contains(RequestId))
            {
                CanceledAutomationRequestIds.Remove(RequestId);
            }
        }
    }

    for (int32 Index = 0; Index < CancellationCallbacks.Num(); ++Index)
    {
        TFunction<void()>& CancellationCallback = CancellationCallbacks[Index];
        // Run the callback on the game thread to avoid races with
        // game-thread-only state. The off-thread path uses a sync
        // FEvent::Wait(), which is a known deadlock hazard if the
        // callback itself dispatches work back to this same queue
        // (the game thread would never free up to run it). Callbacks
        // registered via RegisterAutomationRequestCancellation MUST
        // therefore be lightweight, non-blocking, and must not re-enter
        // the request queue. If a callback needs significant work, it
        // should schedule it via AsyncTask and return immediately.
        if (IsInGameThread())
        {
            CancellationCallback();
        }
        else
        {
            FEvent* CompletionEvent =
                FPlatformProcess::GetSynchEventFromPool(true);
            AsyncTask(
                ENamedThreads::GameThread,
                [Callback = MoveTemp(CancellationCallback),
                 CompletionEvent]() mutable
                {
                    Callback();
                    CompletionEvent->Trigger();
                });
            CompletionEvent->Wait();
            FPlatformProcess::ReturnSynchEventToPool(CompletionEvent);
        }
        // The stop has run, so the work sees it by its own flag: the claim that stood in for it until now goes.
        FScopeLock Lock(&PendingAutomationRequestsMutex);
        ClaimedAutomationRequestIds.Remove(CallbackRequestIds[Index]);
    }
    return RemovedCount > 0 || bNeedsExecutionBarrier ||
        !CancellationCallbacks.IsEmpty();
}

bool UEngineWireSubsystem::TryCancelWaitingAutomationRequest(
    const FString& RequestId)
{
    FScopeLock Lock(&PendingAutomationRequestsMutex);
    if (PendingAutomationRequests.RemoveAll(
            [&RequestId](const FPendingAutomationRequest& Request)
            {
                return Request.RequestId == RequestId;
            }) > 0)
    {
        McpPrequeueGate::ForgetRequestPrincipal(RequestId); // dropped before it ran: it never replies
        return true;
    }
    // Taken into a batch but not started: the drain checks this marker under
    // the same lock before it marks the request active, so it skips it.
    if (InFlightAutomationRequestIds.Contains(RequestId) &&
        !ActiveAutomationRequestIds.Contains(RequestId))
    {
        CanceledAutomationRequestIds.Add(RequestId);
        return true;
    }
    return false;
}

bool UEngineWireSubsystem::CancelAllAutomationRequests()
{
    TArray<FString> RequestIds;
    {
        FScopeLock Lock(&PendingAutomationRequestsMutex);
        RequestIds.Reserve(
            PendingAutomationRequests.Num() +
            InFlightAutomationRequestIds.Num() +
            ActiveAutomationRequestIds.Num() +
            AutomationRequestCancellationCallbacks.Num());
        for (const FPendingAutomationRequest& Request :
             PendingAutomationRequests)
        {
            RequestIds.Add(Request.RequestId);
        }
        RequestIds.Append(InFlightAutomationRequestIds.Array());
        RequestIds.Append(ActiveAutomationRequestIds.Array());
        TArray<FString> CallbackRequestIds;
        AutomationRequestCancellationCallbacks.GenerateKeyArray(
            CallbackRequestIds);
        RequestIds.Append(CallbackRequestIds);
    }
    return CancelAutomationRequests(RequestIds);
}

bool UEngineWireSubsystem::RegisterAutomationRequestCancellation(
    const FString& RequestId,
    TFunction<void()> Callback)
{
    if (RequestId.IsEmpty() || !Callback)
    {
        return false;
    }
    FScopeLock Lock(&PendingAutomationRequestsMutex);
    if (CanceledAutomationRequestIds.Contains(RequestId))
    {
        return false;
    }
    AutomationRequestCancellationCallbacks.Add(
        RequestId, MoveTemp(Callback));
    return true;
}

void UEngineWireSubsystem::ClearAutomationRequestCancellation(
    const FString& RequestId)
{
    FScopeLock Lock(&PendingAutomationRequestsMutex);
    AutomationRequestCancellationCallbacks.Remove(RequestId);
    CanceledAutomationRequestIds.Remove(RequestId);
    ClaimedAutomationRequestIds.Remove(RequestId);
}

bool UEngineWireSubsystem::ClaimAutomationRequestCancellation(const FString& RequestId)
{
    FScopeLock Lock(&PendingAutomationRequestsMutex);
    if (!AutomationRequestCancellationCallbacks.Contains(RequestId)) return false;
    ClaimedAutomationRequestIds.Add(RequestId);
    return true;
}

bool UEngineWireSubsystem::IsAutomationRequestCancellationClaimed(const FString& RequestId)
{
    FScopeLock Lock(&PendingAutomationRequestsMutex);
    return ClaimedAutomationRequestIds.Contains(RequestId);
}

bool UEngineWireSubsystem::CommitAutomationRequest(const FString& RequestId)
{
    FScopeLock Lock(&PendingAutomationRequestsMutex);
    if (ClaimedAutomationRequestIds.Contains(RequestId) || CanceledAutomationRequestIds.Contains(RequestId)) return false;
    AutomationRequestCancellationCallbacks.Remove(RequestId);
    return true;
}

void UEngineWireSubsystem::SendAutomationRejection(
    TSharedPtr<FMcpBridgeWebSocket> TargetSocket,
    const FString& RequestId,
    EAutomationQueueRejection Reason)
{
    FString Code;
    FString Message;
    DescribeQueueRejection(Reason, Code, Message);
    SendAutomationError(TargetSocket, RequestId, Message, Code);
}

void UEngineWireSubsystem::DescribeQueueRejection(
    EAutomationQueueRejection Reason, FString& Code, FString& Message)
{
    Code = TEXT("AUTOMATION_REQUEST_REJECTED");
    Message = TEXT("Automation request rejected");
    switch (Reason)
    {
        case EAutomationQueueRejection::NotAccepting:
            Code = TEXT("AUTOMATION_NOT_ACCEPTING");
            Message = TEXT("Automation request rejected: subsystem is not accepting requests");
            break;
        case EAutomationQueueRejection::AlreadyCanceled:
            Code = TEXT("AUTOMATION_ALREADY_CANCELED");
            Message = TEXT("Automation request rejected: request was already canceled");
            break;
        case EAutomationQueueRejection::QueueFull:
            Code = TEXT("AUTOMATION_QUEUE_FULL");
            Message = TEXT("Automation request rejected: queue is full");
            break;
        case EAutomationQueueRejection::GameThreadStalled:
        {
            // Say what holds the editor and how far it has got (read off the game thread), not only that it is held.
            Code = TEXT("EDITOR_BLOCKED");
            const FString Work = EngineWire::DescribeEditorWork();
            // No handler is running, yet a call that answers later is open: its work runs outside any handler (a test
            // run held the editor for minutes and every other call was told of "a modal dialog or a blocking operation").
            FString Waiting;
            double WaitingSeconds = 0.0;
            if (Work.IsEmpty() && FMcpInflightLedger::Get().NewestWaiting(Waiting, WaitingSeconds))
            {
                Message = FString::Printf(TEXT("Not run: the editor game thread has not ticked for over %d s while %s, a call that answers later, is still running (sent %.0f s ago). If its work holds the editor, send this call again once it has answered; otherwise a modal dialog or a blocking operation holds it."),
                    GameThreadStallSeconds, *Waiting, WaitingSeconds);
                break;
            }
            Message = Work.IsEmpty()
                ? FString::Printf(TEXT("Automation request rejected: the editor game thread has not ticked for over %d s (a modal dialog or a blocking operation is holding it); dismiss it and retry"), GameThreadStallSeconds)
                : FString::Printf(TEXT("Not run: Unreal is %s. Send this call again once that is done; until then every call answers with its progress."), *Work);
            break;
        }
        case EAutomationQueueRejection::SessionQueueFull:
            Code = TEXT("AUTOMATION_SESSION_QUEUE_FULL");
            Message = TEXT("Automation request rejected: this session already has the maximum number of queued requests; retry after your queued work drains");
            break;
        default:
            break;
    }
}
