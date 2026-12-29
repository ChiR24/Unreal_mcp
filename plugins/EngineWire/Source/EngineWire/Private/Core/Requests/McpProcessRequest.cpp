#include "Async/Async.h"
#include "Dom/JsonObject.h"
#include "HAL/PlatformTime.h"
#include "Core/Journal/McpChangeJournal.h"
#include "Core/Requests/McpInflightLedger.h"
#include "Core/Requests/McpSaveValidationScope.h"
#include "Core/Requests/McpUndoLedger.h"
#include "Core/Requests/McpLateReply.h"
#include "Core/Security/McpPrequeueGate.h"
#include "Core/Security/McpReplyScope.h"
#include "Core/Security/McpResolvedPaths.h"
#include "Core/Security/McpWriteBarrier.h"
#include "Domains/ControlActor/Placement/Audit/McpChangeWatch.h"
#include "Domains/Log/McpLogWords.h"
#include "Domains/Debug/Contracts/McpContracts.h"
#include "Domains/Debug/WriteContracts/McpWriteContracts.h"
#include "Domains/Play/McpPlayGuard.h"
#include "Domains/Play/McpPlaySession.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/McpTelemetryRegistry.h"
#include "EngineWireSubsystem.h"
#include "McpConnectionManager.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeLock.h"
#include "Framework/Application/SlateApplication.h" // active-modal pre-flight (Slate is an editor dep)
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Widgets/SWindow.h"
#include "Foundation/Viewport/McpScreenshotResample.h" // McpShaderJobsRemaining

// Publish the currently-executing automation action, when it started and its last progress, so a reader off the
// game thread (the busy refusal, the per-request keep-alive) can say what Unreal is working on while a handler
// blocks the game thread. The lock is held ONLY for the brief set/get — never during the handler. Declared in the
// public EngineWireSubsystem.h so other modules can call it.
namespace EngineWire
{
    static FCriticalSection GInFlightActionCS;
    static FString GInFlightAction;
    static FString GInFlightRequestId;
    static double GInFlightStart = 0.0;
    static double GInFlightProgressTime = 0.0;
    static float GInFlightPercent = -1.0f;
    static FString GInFlightProgress;
    void SetInFlightAction(const FString& InRequestId, const FString& InAction)
    {
        FScopeLock Lock(&GInFlightActionCS);
        GInFlightAction = InAction;
        GInFlightRequestId = InRequestId;
        GInFlightStart = InAction.IsEmpty() ? 0.0 : FPlatformTime::Seconds();
        GInFlightProgressTime = 0.0;
        GInFlightPercent = -1.0f;
        GInFlightProgress.Reset();
    }
    ENGINEWIRE_API FString GetInFlightAction()
    {
        FScopeLock Lock(&GInFlightActionCS);
        return GInFlightAction;
    }
    ENGINEWIRE_API void ReportInFlightProgress(const FString& RequestId, float Percent, const FString& Message)
    {
        FScopeLock Lock(&GInFlightActionCS);
        if (GInFlightAction.IsEmpty() || RequestId != GInFlightRequestId) return;
        GInFlightProgressTime = FPlatformTime::Seconds();
        GInFlightPercent = Percent;
        if (!Message.IsEmpty()) GInFlightProgress = Message;
    }
    ENGINEWIRE_API FString DescribeEditorWork(const FString& ForRequestId)
    {
        const double Now = FPlatformTime::Seconds();
        FString Work;
        {
            FScopeLock Lock(&GInFlightActionCS);
            // A step of the asker's own script: its script's last report says which.
            if (!GInFlightAction.IsEmpty() && !McpPrequeueGate::IsStepRequest(GInFlightRequestId, ForRequestId))
            {
                const bool bOwn = !ForRequestId.IsEmpty() && ForRequestId == GInFlightRequestId;
                Work = FString::Printf(TEXT("%s %s for %.0f s"), bOwn ? TEXT("working on") : TEXT("busy with"),
                    *GInFlightAction, Now - GInFlightStart);
                // Progress names what the request works on (asset paths, folders): only its own caller hears it.
                if (bOwn && !GInFlightProgress.IsEmpty())
                {
                    Work += GInFlightPercent >= 0.0f
                        ? FString::Printf(TEXT(", %.0f%% done: %s"), GInFlightPercent, *GInFlightProgress)
                        : FString::Printf(TEXT(": %s"), *GInFlightProgress);
                    Work += FString::Printf(TEXT(" (reported %.0f s ago)"), Now - GInFlightProgressTime);
                }
            }
        }
        // The engine's own work, which blocks the game thread too (a delete or a material change recompiles shaders).
        const int32 Shaders = McpShaderJobsRemaining();
        if (Shaders > 0)
        {
            Work += FString::Printf(TEXT("%scompiling %d shaders"), Work.IsEmpty() ? TEXT("") : TEXT("; "), Shaders);
        }
        // The server answers while the editor still opens its startup level: nothing runs before the first frame.
        if (GFrameCounter == 0) Work += FString::Printf(TEXT("%sstill starting (%.0f s since its launch)"), Work.IsEmpty() ? TEXT("") : TEXT("; "), Now - GStartTime);
        return Work;
    }
}

void UEngineWireSubsystem::ProcessAutomationRequest(
    const FString &RequestId, const FString &Action,
    const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket,
    ERequestOrigin Origin,
    const TMap<EMcpStateKind, int64> &ExpectedRevisions,
    const FString &SessionKey) {
  UE_LOG(LogEngineWireSubsystem, Verbose,
         TEXT("ProcessAutomationRequest invoked (thread=%s) RequestId=%s "
              "action=%s activeSockets=%d"),
         IsInGameThread() ? TEXT("GameThread") : TEXT("SocketThread"),
         *RequestId, *Action,
         ConnectionManager.IsValid() ? ConnectionManager->GetActiveSocketCount()
                                     : 0);
  // Off the game thread, mid save/GC/load, or re-entrant: queue it (or refuse).
  const auto QueueOrRefuse = [&]() {
    const EAutomationQueueRejection Reason = QueueAutomationRequest(
        RequestId, Action, Payload, RequestingSocket, Origin,
        ExpectedRevisions, SessionKey);
    if (Reason != EAutomationQueueRejection::None) {
      SendAutomationRejection(RequestingSocket, RequestId, Reason);
    }
  };
  if (!IsInGameThread()) {
    QueueOrRefuse();
    return;
  }

  // Guard against unsafe engine states (Saving, GC, Async Loading)
  // Calling StaticFindObject (via ResolveClassByName) during these states can
  // cause crashes.
  if (UE::IsSavingPackage() || IsGarbageCollecting() || IsAsyncLoading()) {
    UE_LOG(LogEngineWireSubsystem, Verbose,
           TEXT("Deferring ProcessAutomationRequest due to active "
                "Serialization/GC/Loading: RequestId=%s Action=%s"),
           *RequestId, *Action);

    QueueOrRefuse();
    return;
  }

  UE_LOG(LogEngineWireSubsystem, Verbose,
         TEXT("Starting ProcessAutomationRequest on GameThread: RequestId=%s "
              "action=%s bProcessingAutomationRequest=%s"),
         *RequestId, *Action,
         bProcessingAutomationRequest ? TEXT("true") : TEXT("false"));

  if (ConnectionManager.IsValid()) {
    ConnectionManager->StartRequestTelemetry(RequestId, Action);
  }

  // Reentrancy guard / enqueue
  if (bProcessingAutomationRequest) {
    QueueOrRefuse();
    return;
  }

  // if the editor is ALREADY blocked on a modal window, do NOT stack another handler on top of it — reply
  // with a clear signal instead of piling onto the freeze. Defensive: the primary fix is the unattended-guard
  // below, which stops handlers from opening a blocking modal in the first place.
  if (FSlateApplication::IsInitialized() &&
      FSlateApplication::Get().GetActiveModalWindow().IsValid()) {
    UE_LOG(LogEngineWireSubsystem, Warning,
           TEXT("ProcessAutomationRequest: refusing dispatch while a modal window is active "
                "RequestId=%s action='%s'"),
           *RequestId, *Action);
    // Named, so the caller can say which dialog to close (the queued requests get the same answer from the modal tick).
    SendModalRefusal(RequestingSocket, RequestId, FSlateApplication::Get().GetActiveModalWindow()->GetTitle().ToString(), ERequestOrigin::WebSocket);
    return;
  }

  // Dispatch really starts HERE - after the reentrancy guard and the modal
  // refusal, both of which re-queue or refuse without running a handler. Closing
  // the queue interval any earlier would attribute a second queue wait to
  // handler time. BeginRequest is idempotent on the start instant, so a queued
  // request keeps the admission timestamp and only gains its bounded action
  // class; a request dispatched inline opens a zero-length queue interval here.
  FMcpTelemetryRegistry::Get().BeginRequest(RequestId, McpPrequeueGate::ResolveActionClass(Action, Payload));
  FMcpTelemetryRegistry::Get().MarkDispatched(RequestId);
  McpPlaySession::RunAfterPlay(RequestId, false); // one put back above still goes first once Play has ended

  bProcessingAutomationRequest = true;
  CurrentRequestOrigin = Origin;
  // force UE unattended-script mode for the duration of handler dispatch so any FMessageDialog / editor
  // confirmation prompt AUTO-ANSWERS its default instead of opening a BLOCKING modal that freezes the game thread
  // (the witnessed force-kill / data-loss class). RAII-restored on every function-scope exit (incl. the early
  // returns and the exception paths below). Non-differential stability fix.
  // Nor a progress window (GIsSilent, which nothing but those reads): the engine puts one up for every asset it saves, a
  // tenth of a second each and longer than most writes take, and it comes to the front while the editor has the focus.
  TGuardValue<bool> UnattendedScriptGuard(GIsRunningUnattendedScript, true), NoProgressWindows(GIsSilent, true);
  // Record which action is now executing (cleared in the ON_SCOPE_EXIT below) so the off-thread watchdog
  // can name it if this handler freezes the game thread.
  {
    const FString SubAction = Payload.IsValid() ? GetJsonStringField(Payload, TEXT("subAction")) : FString();
    EngineWire::SetInFlightAction(RequestId, SubAction.IsEmpty() ? Action : Action + TEXT(" ") + SubAction);
  }
  // The call by tool and action, as the journal names it (a payload may carry its action as action, not subAction).
  FString Called = Payload.IsValid() ? GetJsonStringField(Payload, TEXT("subAction")) : FString();
  Called = Called.IsEmpty() && Payload.IsValid() ? GetJsonStringField(Payload, TEXT("action")) : Called;
  const FString Capability = Called.IsEmpty() || Called == Action ? Action : Action + TEXT(".") + Called;
  // The caller the gate allowed this for: the shared sinks (saves, deletes, the property walk) hold the handler to
  // that caller's paths for whatever it reaches beyond the paths the request named.
  FMcpCapabilityPrincipal Caller;
  const bool bKnownCaller = McpPrequeueGate::FindRequestPrincipal(RequestId, Caller);
  // On disk before the handler runs: if it takes the editor down, the proxy can say which call was running, and the next
  // run whose caller's call it was. Only the subsystem serving the editor's transport records: an in-editor test's own
  // subsystem (NewObject, no transport) runs fixture requests that never reply, and they stayed in the editor's file.
  if (NativeTransport)
  {
    FMcpInflightLedger::Get().Dispatch(RequestId, Capability, bKnownCaller ? McpCapabilityPrincipal::CallOwner(Caller) : FString());
  }
  bool bDispatchHandled = false;
  bool bErrorCaptureStarted = false;
  const double DispatchStartSeconds = FPlatformTime::Seconds();

  {
    ON_SCOPE_EXIT {
      // A reply held while the handler's transaction was open goes now, with every capture still running.
      McpUndoLedger::Flush();
      // Not replied by now: what it changed outside its caller's paths is undone at once, its steps still on top (McpWriteBarrier).
      McpWriteBarrier::SettleBracket(RequestId);
      // A call that has not replied by now answers later (a playtest, a sample run): it is listed as waiting.
      FMcpInflightLedger::Get().Wait(RequestId);
      // Its reply's later bracket (RunLatentReply) then counts the steps this dispatch left, as the handler's own Park does.
      if (FMcpInflightLedger::Get().IsOpen(RequestId)) McpUndoLedger::Park(RequestId);
      // =====================================================================
      // End Error Capture and check for captured errors
      // =====================================================================
      TArray<FString> CapturedErrors;
      bool bHadEngineErrors = false;
      if (bErrorCaptureStarted)
      {
        if (FMcpInflightLedger::Get().IsOpen(RequestId)) HoldCapturedWarnings(RequestId); // for the reply sent later
        CapturedErrors = EndErrorCapture();
        bHadEngineErrors = HasCapturedErrors();
      }

      if (bHadEngineErrors && bDispatchHandled)
      {
        UE_LOG(LogEngineWireSubsystem, Warning,
               TEXT("ProcessAutomationRequest: Handler reported success but "
                    "engine errors were detected for RequestId=%s action='%s'. "
                    "Errors: %s"),
               *RequestId, *Action,
               CapturedErrors.Num() > 0 ? *FString::Join(CapturedErrors, TEXT("; ")) : TEXT("unknown"));

        // The handler response path converts successful responses to
        // ENGINE_ERROR failures when captured errors exist. Keep this warning as
        // a secondary audit trail for handlers that returned after logging an
        // engine error.
      }

      McpChangeWatch::End();
      McpUndoLedger::End();
      McpChangeJournal::EndRequest();
      bProcessingAutomationRequest = false;
      EngineWire::SetInFlightAction(FString(), FString()); // clear the in-flight action on every exit path
      CurrentRequestOrigin = ERequestOrigin::WebSocket;
      const double DispatchEndSeconds = FPlatformTime::Seconds();
      const double DurationMs =
          (DispatchEndSeconds - DispatchStartSeconds) * 1000.0;
      if (bDispatchHandled) {
        UE_LOG(LogEngineWireSubsystem, Verbose,
               TEXT("ProcessAutomationRequest: Completed "
                    "RequestId=%s action='%s' (%.3f ms) engineErrors=%s"),
               *RequestId, *Action, DurationMs,
               bHadEngineErrors ? TEXT("true") : TEXT("false"));
      } else {
        UE_LOG(LogEngineWireSubsystem, Warning,
               TEXT("ProcessAutomationRequest: No handler consumed "
                    "RequestId=%s action='%s' (%.3f ms)"),
               *RequestId, *Action, DurationMs);
        // Nothing consumed the request and no response was sent, so the
        // connection-manager terminal path will never fire for it. Closing it
        // here is what stops this outcome from staying log-only. EndRequest is a
        // no-op once a terminal has already been recorded, so the handled paths
        // above cannot be double counted.
        FMcpTelemetryRegistry::Get().EndRequest(
            RequestId, TEXT("failure"), TEXT("internal"));
        FMcpInflightLedger::Get().Done(RequestId);
      }
    };

    // =========================================================================
    // Begin Error Capture for this request
    // =========================================================================
    // This captures engine-level errors (like ensure failures) that occur
    // during handler execution. SendAutomationResponse checks the capture and
    // turns otherwise successful responses into ENGINE_ERROR failures so tool
    // responses stay aligned with the Unreal log.
    BeginErrorCapture();
    bErrorCaptureStarted = true;
    // Whatever actors the handler spawns, moves or redraws are checked when it replies (McpChangeWatch::AddWarnings),
    // and the undo steps it leaves are read from the transaction buffer (McpUndoLedger::Describe).
    McpChangeWatch::Begin(RequestId);
    McpUndoLedger::Begin(RequestId);
    // What changes until the handler returns is this server's doing in the change journal, named by the call.
    McpChangeJournal::BeginRequest(RequestId, Called.IsEmpty() ? Action : Action + TEXT(" ") + Called);

    // Map this requestId to the requesting socket so responses can be
    // delivered reliably
    if (!RequestId.IsEmpty() && RequestingSocket.IsValid() &&
        ConnectionManager.IsValid()) {
      ConnectionManager->RegisterRequestSocket(RequestId, RequestingSocket);
    }

    const McpCapabilityPrincipal::FActiveRequestScope CallerScope(bKnownCaller ? &Caller : nullptr);
    // What a path-restricted caller's call changes is judged whole before its reply goes (McpWriteBarrier).
    const McpWriteBarrier::FScope WriteBarrier(RequestId);
    // What it named, which its reply may say back to it (McpReplyScope, in the reply funnel), and the words it supplied,
    // by which no line it logs is judged (McpLogWords): every one or none, a call supplying more being refused unrun.
    if (bKnownCaller && Caller.IsPathRestricted()) { McpReplyScope::Remember(RequestId, Payload); }
    if (bKnownCaller && Caller.IsPathRestricted() && !McpLogWords::Remember(RequestId, Payload)) { bDispatchHandled = true; return SendAutomationError(RequestingSocket, RequestId, McpLogWords::Refusal(), TEXT("INVALID_ARGUMENT")); }
    const McpLogWords::FScope SuppliedWords(RequestId);
    const FMcpSaveValidationScope SaveValidation; // the reply validates; no Message Log window per save
    // A client's call (a socket's, or the native endpoint's) passed the gate, which keeps its caller until the call
    // ends. None on record means it was lost: the call is refused, never run as nobody, whom no path limit holds.
    if (!bKnownCaller && (Origin == ERequestOrigin::NativeHTTP || RequestingSocket.IsValid())) {
      bDispatchHandled = true;
      return SendAutomationError(RequestingSocket, RequestId, TEXT("No caller is on record for this call, so it was not run."), TEXT("SCOPE_NOT_GRANTED"));
    }
    FMcpInflightLedger::Get().WarnIfEndedIn(Capability, bKnownCaller ? &Caller : nullptr);

    // Every value as the handler will read it, under any key: a relative path, a content file, a redirector. The
    // socket-thread gate could not root them; nothing has run, so a refusal refunds a consent grant like the gate's.
    const FString OutsidePaths = McpResolvedPaths::Refusal(Payload);
    if (!OutsidePaths.IsEmpty()) {
      bDispatchHandled = true;
      return SendAutomationError(RequestingSocket, RequestId, OutsidePaths, McpResolvedPaths::RefusalCode());
    }
    // A Play session, or the level a Play copies, withheld from the caller is not driven, ended or started for it.
    if (const FString Withheld = McpPlayGuard::Refusal(Action, Payload); !Withheld.IsEmpty()) {
      bDispatchHandled = true;
      return SendAutomationError(RequestingSocket, RequestId, Withheld, McpResolvedPaths::RefusalCode());
    }

    // What the call requires (options.require) is judged here, inside the request's brackets, so a refusal is
    // answered like any reply and nothing has run.
    if (!McpContracts::Admit(*this, RequestId, RequestingSocket)) {
      bDispatchHandled = true;
      return;
    }

    // ---------------------------------------------------------
    // Check Handler Registry (O(1) dispatch)
    // ---------------------------------------------------------
    McpPrequeueGate::NoteDispatchStarted(RequestId); // from here a failed reply keeps its consent grant spent
    // A write's named objects are read now, to be read again and judged when it answers (McpWriteContracts.h).
    McpWriteContracts::Begin(RequestId, Payload);
    if (const FAutomationHandler *Handler = AutomationHandlers.Find(Action)) {
      if ((*Handler)(RequestId, Action, Payload, RequestingSocket)) {
        bDispatchHandled = true;
        return;
      }
    }

    // Unhandled action
    bDispatchHandled = true;
    SendAutomationError(
        RequestingSocket, RequestId,
        FString::Printf(TEXT("Unknown automation action: %s"), *Action),
        TEXT("UNKNOWN_ACTION"));
  }
}

bool UEngineWireSubsystem::RunHandlerInProcess(const FString &RequestId, const FString &Action,
                                               const TSharedPtr<FJsonObject> &Payload,
                                               TSharedPtr<FMcpBridgeWebSocket> Socket) {
  const FAutomationHandler *Handler = AutomationHandlers.Find(Action);
  if (!Handler) return false;
  // A script step's values are held as a direct call's are, under the script caller's principal, and what it named
  // may be said back to it as to a direct call (its reply is confined when it is taken, McpReplyScope).
  if (McpReplyScope::HeldCaller(RequestId)) { McpReplyScope::Remember(RequestId, Payload); }
  const FString OutsidePaths = McpResolvedPaths::Refusal(Payload);
  if (!OutsidePaths.IsEmpty()) {
    SendAutomationError(Socket, RequestId, OutsidePaths, McpResolvedPaths::RefusalCode());
    return true;
  }
  if (const FString Withheld = McpPlayGuard::Refusal(Action, Payload); !Withheld.IsEmpty()) { SendAutomationError(Socket, RequestId, Withheld, McpResolvedPaths::RefusalCode()); return true; }
  McpChangeJournal::LetRegistryReadSaves();
  return (*Handler)(RequestId, Action, Payload, Socket);
}
