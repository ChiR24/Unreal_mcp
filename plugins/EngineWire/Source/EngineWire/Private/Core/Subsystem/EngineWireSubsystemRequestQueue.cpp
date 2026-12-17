#include "EngineWireSubsystem.h"

#include "Async/Async.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Core/Requests/McpRequestOriginRegistry.h"
#include "Core/Security/McpPrequeueGate.h"
#include "Domains/ControlEditor/Checkpoint/McpEditorCheckpointPoints.h"
#include "Domains/Play/McpPlaySession.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/Diagnostics/McpDiagnosticsSnapshot.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Foundation/McpLiveStateRevisions.h"
#include "Foundation/McpTelemetryRegistry.h"
#include "MCP/RemoteAccess/McpRemoteAccess.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"


EAutomationQueueRejection UEngineWireSubsystem::QueueAutomationRequest(
    const FString& RequestId,
    const FString& Action,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket,
    ERequestOrigin Origin,
    const TMap<EMcpStateKind, int64>& ExpectedRevisions,
    const FString& SessionKey)
{
    FPendingAutomationRequest Pending;
    Pending.RequestId = RequestId;
    Pending.Action = Action;
    Pending.Payload = Payload;
    Pending.RequestingSocket = RequestingSocket;
    Pending.Origin = Origin;
    Pending.ExpectedRevisions = ExpectedRevisions;
    Pending.SessionKey = McpQueueFairness::ResolveSessionKey(
        SessionKey, RequestingSocket.Get());

    // Those that wait for Play to end are counted apart: they are many while somebody plays, and the calls of that Play go on.
    const bool bWaits = McpPlaySession::RunsAfterPlay(RequestId);
    EAutomationQueueRejection Rejection = EAutomationQueueRejection::None;
    int32 AdmissionDepth = 0; // read in the lock, just before the Add, so it is race-free
    {
        FScopeLock Lock(&PendingAutomationRequestsMutex);
        int32 PendingNum = 0, SessionPendingNum = 0;
        for (const FPendingAutomationRequest& Queued : PendingAutomationRequests)
        {
            if (McpPlaySession::RunsAfterPlay(Queued.RequestId) == bWaits)
            {
                ++PendingNum;
                SessionPendingNum += Queued.SessionKey == Pending.SessionKey ? 1 : 0;
            }
        }
        if (!bAcceptingAutomationRequests)
        {
            Rejection = EAutomationQueueRejection::NotAccepting;
        }
        else if (CanceledAutomationRequestIds.Remove(RequestId) > 0)
        {
            Rejection = EAutomationQueueRejection::AlreadyCanceled;
        }
        // Per-session admission cap, checked BEFORE the global cap so a
        // flooding session gets the precise refusal instead of a generic
        // QueueFull, and so it can never consume every global slot and starve
        // sessions that have nothing queued at all. The anonymous lane is
        // exempt: no remote client can reach it (a WebSocket request always
        // carries its socket, a native MCP request always carries its session
        // id), it only receives in-process re-queues from the save/GC/async-load
        // deferral path, and refusing those would turn a deferral into a lost
        // request. It stays bounded by the global cap below, as those that
        // wait for Play are.
        else if (Pending.SessionKey != McpQueueFairness::AnonymousSessionKey() && !bWaits)
        {
            if (SessionPendingNum >=
                FMcpQueueFairnessState::MaxPendingRequestsPerSession)
            {
                UE_LOG(
                    LogEngineWireSubsystem,
                    Warning,
                    TEXT("Session automation queue is full (%d pending); rejecting action=%s"),
                    SessionPendingNum,
                    *Action);
                Rejection = EAutomationQueueRejection::SessionQueueFull;
            }
        }
        if (Rejection == EAutomationQueueRejection::None &&
            PendingNum >= MaxPendingAutomationRequests)
        {
            UE_LOG(
                LogEngineWireSubsystem,
                Warning,
                TEXT("Automation request queue is full; rejecting action=%s"),
                *Action);
            Rejection = EAutomationQueueRejection::QueueFull;
        }
        if (Rejection != EAutomationQueueRejection::None)
        {
            // Recorded while the lock is held so the queue-depth read is race-free.
            FString Code;
            FString Unused;
            DescribeQueueRejection(Rejection, Code, Unused);
            FMcpDiagnosticsSnapshot::Get().RecordRefusal(RequestId, Code, PendingAutomationRequests.Num());
        }
        else
        {
            AdmissionDepth = PendingAutomationRequests.Num();
            PendingAutomationRequests.Add(MoveTemp(Pending));
        }
    }

    // Queue refusal: the refusal record is memory-only in-lock; its disk
    // write is deferred OFF the lock to the game thread, so a hard crash after
    // StopAcceptingAutomationRequests() (or on an empty queue) still leaves the
    // last refusal persisted. The admission path coalesces its
    // records into the next tick's pre-dispatch persist instead.
    if (Rejection != EAutomationQueueRejection::None)
    {
        FMcpDiagnosticsSnapshot::PersistCurrentAsync();
        return Rejection;
    }

    // Admission records memory-only on the socket/HTTP thread. The
    // depth was read in-lock above; these store calls take the store's own
    // mutex. NO latch - every WebSocket admission records handshake
    // success (last-writer-wins under the store mutex, always fresh). An
    // admitted WS automation_request PROVES the bridge_hello gate passed for
    // THIS connection; a later 4004/4005 close overwrites ok=false.
    FMcpDiagnosticsSnapshot::Get().RecordAdmission(RequestId, FString(), Action,
        Origin == ERequestOrigin::NativeHTTP ? TEXT("NativeHTTP") : TEXT("WebSocket"), AdmissionDepth);
    if (Origin == ERequestOrigin::WebSocket) { FMcpDiagnosticsSnapshot::Get().RecordHandshake(true); }

    // The origin has to outlive the synchronous dispatch that consumes this
    // request: a handler that defers its reply answers after
    // ProcessAutomationRequest has already reset CurrentRequestOrigin, and
    // without this record its response is routed to the wrong transport and
    // dropped. Recorded by the admitting caller, so it states the truth of THIS
    // request rather than inferring an owner from a pending-id lookup.
    FMcpRequestOriginRegistry::Get().Record(RequestId, Origin);

    // Opens the queue-wait interval at ADMISSION. The matching MarkDispatched
    // below closes it at dispatch, so queue wait is a measured delta between two
    // reads of one injectable clock rather than an estimate.
    FMcpTelemetryRegistry::Get().BeginRequest(RequestId, FString());

    UE_LOG(
        LogEngineWireSubsystem,
        Verbose,
        TEXT("Queued automation request for core ticker: RequestId=%s action=%s"),
        *RequestId,
        *Action);
    return EAutomationQueueRejection::None;
}

void UEngineWireSubsystem::StartAcceptingAutomationRequests()
{
    FScopeLock Lock(&PendingAutomationRequestsMutex);
    bAcceptingAutomationRequests = true;
}

void UEngineWireSubsystem::StopAcceptingAutomationRequests()
{
    FScopeLock Lock(&PendingAutomationRequestsMutex);
    bAcceptingAutomationRequests = false;
}

void UEngineWireSubsystem::ProcessPendingAutomationRequests()
{
    if (!IsInGameThread())
    {
        AsyncTask(
            ENamedThreads::GameThread,
            [this]() { this->ProcessPendingAutomationRequests(); });
        return;
    }

    // Single mutation lane, guard 1 of 2: a nested drain is refused outright.
    // AutomationRequestExecutionMutex cannot carry this — FCriticalSection is
    // RECURSIVE, so the same game thread re-entering it (a handler that pumps
    // the ticker while it runs) would sail straight through and dequeue a
    // second request INSIDE the first one's dispatch. That is the only way this
    // scheduler could ever open a second lane, so it is closed here.
    if (QueueFairness.bDraining)
    {
        return;
    }
    TGuardValue<bool> DrainGuard(QueueFairness.bDraining, true);

    TArray<FPendingAutomationRequest> LocalQueue;
    int32 PendingCountAfterBatch = 0; // the post-batch remainder, read in the lock
    {
        FScopeLock Lock(&PendingAutomationRequestsMutex);
        if (PendingAutomationRequests.Num() == 0)
        {
            return;
        }
        TArray<McpPlaySession::FQueuedCall> Calls;
        for (const FPendingAutomationRequest& Queued : PendingAutomationRequests)
        {
            const FString Called = Queued.Payload.IsValid() ? GetJsonStringField(Queued.Payload, TEXT("subAction")) : FString();
            const bool bStartsPlay = Called == TEXT("run_play_tests") || (Called == TEXT("play") && Queued.Action == TEXT("control_editor")) ||
                (Queued.Payload.IsValid() && GetJsonBoolField(Queued.Payload, TEXT("startPlay")));
            Calls.Add({Queued.RequestId, Called == TEXT("run_script") || Called == TEXT("run_recipe"), bStartsPlay});
        }
        // A call sent with options.afterPlay stays queued while Play runs, and while a Live Coding patch goes in: the
        // engine marks nothing unsaved then, so its change would be lost. A script, or the start of Play, stays queued
        // while another script runs.
        const TArray<int32> Ready = McpPlaySession::ServableNow(
            Calls, McpHandlerUtils::IsPlaySessionRunning() || IsReloadActive(), McpEditorCheckpoint::OtherScriptRunning(FString()));
        TArray<FString> SessionKeys;
        for (const int32 Index : Ready)
        {
            SessionKeys.Add(PendingAutomationRequests[Index].SessionKey);
        }
        const int32 BatchSize = FMath::Min(MaxAutomationRequestsPerTick, Ready.Num());
        TArray<int32> SelectedIndices;
        McpQueueFairness::SelectFairBatch(
            SessionKeys, BatchSize, QueueFairness.LastServedSessionKey,
            SelectedIndices);
        LocalQueue.Reserve(SelectedIndices.Num());
        for (int32& Index : SelectedIndices)
        {
            Index = Ready[Index];
            LocalQueue.Add(PendingAutomationRequests[Index]);
            InFlightAutomationRequestIds.Add(
                PendingAutomationRequests[Index].RequestId);
        }
        if (LocalQueue.Num() > 0)
        {
            QueueFairness.LastServedSessionKey = LocalQueue.Last().SessionKey;
        }
        // Descending so each removal cannot shift an index still to be removed.
        SelectedIndices.Sort([](const int32 A, const int32 B) { return A > B; });
        for (const int32 Index : SelectedIndices)
        {
            PendingAutomationRequests.RemoveAt(
                Index, 1, MCP_DISALLOW_SHRINKING);
        }
        PendingCountAfterBatch = PendingAutomationRequests.Num();
    }

    for (const FPendingAutomationRequest& Req : LocalQueue)
    {
        // Lock-ordering invariant: AutomationRequestExecutionMutex and
        // PendingAutomationRequestsMutex MUST remain strictly sequential here.
        // They are never held simultaneously. EngineWireSubsystemRequestQueueCancellation.cpp
        // and the lock-order block in McpNativeTransport.h rely on this — any
        // future change that nests them risks deadlock.
        //
        // The block below follows the same three-step pattern as
        // CancelAutomationRequests (Pending → Execution → Pending):
        //   1. Acquire Pending, decide whether to skip (canceled) or mark
        //      active, then RELEASE Pending.
        //   2. Acquire Execution as the cancel barrier, run the request,
        //      RELEASE Execution.
        //   3. Acquire Pending, remove from active set, RELEASE Pending.
        // This keeps the two critical sections strictly sequential.
        bool bSkip = false;
        {
            FScopeLock Lock(&PendingAutomationRequestsMutex);
            if (CanceledAutomationRequestIds.Remove(Req.RequestId) > 0)
            {
                InFlightAutomationRequestIds.Remove(Req.RequestId);
                bSkip = true;
            }
            else
            {
                ActiveAutomationRequestIds.Add(Req.RequestId);
            }
        }
        if (bSkip)
        {
            McpPrequeueGate::ForgetRequestPrincipal(Req.RequestId); // cancelled before it ran: the call ends here
            continue;
        }
        const auto Refuse = [this, &Req](const FString& Message, const TCHAR* Code)
        {
            McpPlaySession::RunAfterPlay(Req.RequestId, false);
            SendAutomationResponse(Req.RequestingSocket, Req.RequestId, false, Message, nullptr, Code, Req.Origin);
            FScopeLock Lock(&PendingAutomationRequestsMutex);
            ActiveAutomationRequestIds.Remove(Req.RequestId);
            InFlightAutomationRequestIds.Remove(Req.RequestId);
        };
        // An app signed in from outside may have been signed out while its call waited here, by a call of this same
        // batch or on another thread: the transport's sweep that ends its calls runs after this queue, not before.
        if (McpRemoteAccess::MayNoLongerRun(Req.RequestId))
        {
            Refuse(TEXT("The app that sent this call was signed out, or remote access was switched off, before Unreal started it: nothing ran."),
                   TEXT("REMOTE_NOT_PERMITTED"));
            continue;
        }
        // One that waited for Play to end starts long after the gate let it in: what may have changed since is asked again.
        const FMcpAuthorizationDecision Still = McpPlaySession::RunsAfterPlay(Req.RequestId)
            ? McpPrequeueGate::StillAllowed(Req.RequestId, Req.Action, Req.Payload) : FMcpAuthorizationDecision::Allow();
        if (!Still.bAllowed)
        {
            Refuse(Still.Message, *Still.ErrorCode);
            continue;
        }
        // Authoritative precondition gate. It runs HERE — on the game
        // thread, after the queue wait, immediately before dispatch — so a state
        // change that lands between enqueue and dispatch still refuses. Checking
        // at parse or transport time would admit a request the editor has already
        // invalidated. Origin is passed explicitly because CurrentRequestOrigin
        // is only set inside the ProcessAutomationRequest we are skipping.
        // A caller held to content paths pins, and is refused against, its own reach's revisions: another team's
        // edits never refuse its call, nor does a refusal give their number.
        EMcpStateKind StaleKind = EMcpStateKind::Selection;
        int64 StaleExpected = 0;
        int64 StaleCurrent = 0;
        FMcpCapabilityPrincipal Pinner;
        const bool bKnownPinner = McpPrequeueGate::FindRequestPrincipal(Req.RequestId, Pinner);
        if (Req.ExpectedRevisions.Num() > 0 &&
            !FMcpLiveStateRevisions::Get().CheckPreconditionsFor(bKnownPinner ? Pinner.AllowedPathPrefixes : TArray<FString>(),
                Req.ExpectedRevisions, StaleKind, StaleExpected, StaleCurrent))
        {
            Refuse(FString::Printf(
                       TEXT("Editor '%s' state changed since it was read (expected %lld, current %lld). Re-read the state and retry."),
                       FMcpLiveStateRevisions::KeyFor(StaleKind), StaleExpected, StaleCurrent),
                   FMcpLiveStateRevisions::StaleStateErrorCode);
            continue;
        }
        {
            FScopeLock ExecutionLock(&AutomationRequestExecutionMutex);
            // Single mutation lane, guard 2 of 2: the lane is asserted, not
            // assumed. Depth is raised only here, around the one call that
            // mutates the editor, so a depth above 1 means two mutations are
            // in flight at once.
            ++QueueFairness.DispatchDepth;
            ON_SCOPE_EXIT { --QueueFairness.DispatchDepth; };
            FMcpTelemetryRegistry::Get().MarkDispatched(Req.RequestId);
            checkf(
                QueueFairness.DispatchDepth == 1 && IsInGameThread(),
                TEXT("MCP editor mutation lane violated: depth=%d gameThread=%d"),
                QueueFairness.DispatchDepth,
                IsInGameThread() ? 1 : 0);
            // Pre-dispatch refresh immediately before mutation dispatch:
            // this inline game-thread persist is THE crash anchor - a hard
            // crash after this line leaves the last pre-dispatch record on disk.
            FMcpDiagnosticsSnapshot::Get().RecordPreDispatch(Req.RequestId, PendingCountAfterBatch);
            FMcpDiagnosticsSnapshot::Get().PersistCurrent();
            // The pins and the session lane travel WITH the request. If the
            // dispatch below defers again (GC / async load) or hits the
            // reentrancy guard, ProcessAutomationRequest re-queues, and passing
            // these through is what stops that second hop from silently
            // dropping the live-state precondition and the session identity.
            ProcessAutomationRequest(
                Req.RequestId,
                Req.Action,
                Req.Payload,
                Req.RequestingSocket,
                Req.Origin,
                Req.ExpectedRevisions,
                Req.SessionKey);
        }
        {
            FScopeLock Lock(&PendingAutomationRequestsMutex);
            ActiveAutomationRequestIds.Remove(Req.RequestId);
            InFlightAutomationRequestIds.Remove(Req.RequestId);
            CanceledAutomationRequestIds.Remove(Req.RequestId);
        }
    }
}
