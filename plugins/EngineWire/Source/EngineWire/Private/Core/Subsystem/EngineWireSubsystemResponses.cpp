#include "EngineWireSubsystem.h"

#include "Engine/World.h"
#include "UObject/Package.h"
#include "MCP/Transport/McpNativeTransport.h"
#include "Foundation/BridgeHelpers/Security/McpSecretMask.h"
#include "Core/Journal/McpChangeJournal.h"
#include "Core/Journal/McpChangeJournalState.h"
#include "Core/Requests/McpInflightLedger.h"
#include "Core/Requests/McpRequestOriginRegistry.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Core/Requests/McpUndoLedger.h"
#include "Core/Security/McpPrequeueGate.h"
#include "Core/Security/McpReplyScope.h"
#include "Core/Security/McpWriteBarrier.h"
#include "Core/Subsystem/EngineWireSubsystemResponseEnrichment.h"
#include "Domains/ControlActor/Placement/Audit/McpChangeWatch.h"
#include "Domains/Debug/Contracts/McpContracts.h"
#include "Domains/Debug/WriteContracts/McpWriteContracts.h"
#include "Domains/Performance/ShipReadiness/McpShipReadiness.h"
#include "Domains/Play/McpPlaySession.h"
#include "Core/Journal/McpValidateDelta.h"
#include "Foundation/Diagnostics/McpDiagnosticsSnapshot.h"
#include "Foundation/Diagnostics/McpLowMemory.h"
#include "Foundation/McpTelemetryRegistry.h"
#include "Core/Subsystem/EngineWireSubsystemResponseSanitization.h"
#include "Transport/WebSocket/McpBridgeWebSocket.h"
#include "McpConnectionManager.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsResponses.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Foundation/Viewport/McpPictureQuality.h"
#include "Foundation/Viewport/McpViewPin.h"

namespace
{
// An error CODE is a SCREAMING_SNAKE token. Anything else in that slot is a
// human sentence a dispatch wrapper forwarded out of the handler's `error`
// field, which is not the same thing.
bool LooksLikeErrorCode(const FString& Candidate)
{
    for (const TCHAR Ch : Candidate)
    {
        if ((Ch < TEXT('A') || Ch > TEXT('Z')) && (Ch < TEXT('0') || Ch > TEXT('9')) && Ch != TEXT('_')) { return false; }
    }
    return !Candidate.IsEmpty();
}

}

void UEngineWireSubsystem::BroadcastAutomationEvent(const TSharedPtr<FJsonObject>& Event,
                                                    TFunctionRef<bool(const FMcpCapabilityPrincipal&)> MayRead)
{
    if (!Event.IsValid())
    {
        UE_LOG(LogEngineWireSubsystem, Warning, TEXT("Automation event broadcast skipped because the event object was invalid"));
        return;
    }

    FString SerializedEvent;
    const TSharedRef<TJsonWriter<>> Writer =
        TJsonWriterFactory<>::Create(&SerializedEvent);
    if (!FJsonSerializer::Serialize(Event.ToSharedRef(), Writer))
    {
        UE_LOG(
            LogEngineWireSubsystem,
            Warning,
            TEXT("Automation event broadcast skipped because serialization failed"));
        return;
    }

    if (ConnectionManager.IsValid())
    {
        ConnectionManager->SendRawMessageToLogSubscribers(SerializedEvent, MayRead);
    }

    if (NativeTransport)
    {
        NativeTransport->BroadcastLogEventNotification(Event, MayRead);
    }
}

void UEngineWireSubsystem::SendAutomationResponse(
    TSharedPtr<FMcpBridgeWebSocket> TargetSocket,
    const FString& RequestId,
    const bool bSuccess,
    const FString& Message,
    const TSharedPtr<FJsonObject>& Result,
    const FString& ErrorCode,
    ERequestOrigin Origin)
{
    using namespace EngineWireSubsystemResponse;
    // A path-restricted caller's reply is read on the game thread, where content can be looked up (McpReplyScope).
    if (McpReplyScope::MovedToGameThread(RequestId, [Self = TWeakObjectPtr<UEngineWireSubsystem>(this), TargetSocket, RequestId, bSuccess, Message, Result, ErrorCode, Origin]()
        { if (Self.IsValid()) { Self->SendAutomationResponse(TargetSocket, RequestId, bSuccess, Message, Result, ErrorCode, Origin); } })) { return; }
    // A reply sent inside the handler's still-open transaction waits until the handler returns (McpUndoLedger::Hold).
    if (McpUndoLedger::Hold(RequestId, [this, TargetSocket, RequestId, bSuccess, Message, Result, ErrorCode, Origin]()
        { SendAutomationResponse(TargetSocket, RequestId, bSuccess, Message, Result, ErrorCode, Origin); })) { return; }
    McpPictureQuality::GiveBack(RequestId);
    McpViewBefore::GiveBack(RequestId);
    // From here until it is sent, a path-restricted caller's reply is built as that caller, however late it comes (held
    // until its handler returned, from a ticker or a task, or as the refusal below): what it is told is judged for it.
    const McpReplyScope::FHeldReply HeldReply(RequestId);
    const FMcpCapabilityPrincipal* const HeldCaller = HeldReply.Caller();
    // A path-restricted caller's call that changed content outside its paths: its steps undone, its reply a refusal. A
    // step's reply too, before a batch or script takes it: the refusal is what that caller reads.
    if (McpWriteBarrier::Rollback(RequestId, [&](const FString& Why, const TSharedPtr<FJsonObject>& Undone, const FString& Code)
        { SendAutomationResponse(TargetSocket, RequestId, false, Why, Undone, Code, Origin); })) { return; }
    // A batch running this handler in-process wants the reply as data, not on a wire. A script awaiting a step that
    // answers later also learns whether it came inside a request's brackets (what made it was attributed) and the errors
    // the engine logged in them, and the warnings when those brackets are its own: in its script's, the script's reply
    // has them.
    FMcpResponseCaptureRegistry& Capture = FMcpResponseCaptureRegistry::Get();
    // A step its script stopped waiting for at the deadline answers now: the call ends here, unread, and the caller kept
    // for it until now (its late work stayed held to that caller's paths) goes with it.
    // Either way the step's own touch records (a latent step's brackets keep them under its id) go with its reply; the
    // parent's stay, under the parent's id.
    if (Capture.DropAbandoned(RequestId))
    {
        McpPrequeueGate::ForgetRequestPrincipal(RequestId);
        McpReplyScope::Forget(RequestId);
        McpChangeJournal::ForgetTouches(RequestId);
        return;
    }
    if (Capture.IsCapturing(RequestId))
    {
        // A step run for a path-restricted caller (a script's, a recipe's, a reprove audit's) is handed what the same
        // call made directly would be told: confined to that caller's paths, so nothing the run builds from it (a value,
        // a count, a branch) can say what was left out. A batch's step has no caller of its own and is taken as it is.
        FString StepMessage = Message;
        TSharedPtr<FJsonObject> StepResult = Result;
        const bool bOwnBrackets = bProcessingAutomationRequest && McpChangeJournal::JournalState().RequestId == RequestId;
        // What a step that answers later changed in brackets of its own is judged with its script's reply, or here.
        if (bOwnBrackets)
        {
            if (bSuccess && !StepResult.IsValid()) { StepResult = MakeShared<FJsonObject>(); }
            if (bSuccess && !McpChangeWatch::KeepForScript(RequestId)) { McpChangeWatch::AddWarnings(RequestId, StepResult); }
            McpChangeJournal::AddChangedPackages(RequestId, StepResult); // a failed one's too: a list changed those before the one that failed
        }
        if (HeldCaller) { McpReplyScope::Confine(*HeldCaller, RequestId, StepMessage, StepResult); }
        if (Capture.TryCapture(RequestId, bSuccess, StepMessage, StepResult, ErrorCode, bProcessingAutomationRequest,
                               bProcessingAutomationRequest ? GetCapturedErrorMessages() : TArray<FString>(),
                               bOwnBrackets ? GetCapturedWarningMessages() : TArray<FString>()))
        {
            McpChangeJournal::ForgetTouches(RequestId);
            return;
        }
    }

    ClearAutomationRequestCancellation(RequestId);

    // A write whose state breaks a contract mined for its capability answers CONTRACT_VIOLATED (McpWriteContracts.h).
    TSharedPtr<FJsonObject> Judged;
    FString Broken;
    if (McpWriteContracts::SettleReply(RequestId, bSuccess && bProcessingAutomationRequest, Result, Judged, Broken))
    {
        SendAutomationResponse(TargetSocket, RequestId, false, Broken, Judged, TEXT("CONTRACT_VIOLATED"), Origin);
        return;
    }

    // The gate burns the caller's single-use consent grant BEFORE the handler
    // runs, so a handler that refuses -- a misspelled component name, a path
    // that resolves to nothing -- used to cost the grant for a call that
    // changed nothing, and the retry needed a fresh describe. Hand it back on
    // a failure that changed nothing (a partial delete keeps it burned); a call
    // that succeeded keeps the burn, so replay protection is unchanged.
    if (bSuccess) { McpPrequeueGate::ForgetConsentForRequest(RequestId); }
    else { McpPrequeueGate::RefundConsentForRequest(RequestId); }
    const bool bWithheld = McpPrequeueGate::IsRequestWithheld(RequestId); // kept on the request's record, which goes now
    McpPrequeueGate::ForgetRequestPrincipal(RequestId);

    FString EffectiveMessage = Message;
    FString EffectiveErrorCode = ErrorCode;
    TSharedPtr<FJsonObject> EffectiveResult = Result;

    if (bSuccess && bProcessingAutomationRequest)
    {
        // Warnings were captured alongside errors and then never read, so every
        // "it worked, but..." the engine logged died at this line. Both are
        // copied unconditionally now; an empty capture copies empty arrays.
        FRequestErrorCapture Captured;
        {
            FScopeLock Lock(&ErrorCaptureMutex);
            Captured = CurrentErrorCapture;
        }

        // Name the world this request ran against. An actor mutation reports success for
        // whichever world was current at that instant; if a level load then replaces it, the actor is
        // unreachable and the receipt gives no hint. Reporting the world (and flagging a transient
        // /Temp one) makes that detectable. The play world wins while Play runs, since that is the world an
        // actor-facing request actually touched. A world a path-restricted caller is not given adds nothing,
        // not even whether its game is paused.
        FString WorldName;
        bool bTransientWorld = false;
        UWorld* const ContextWorld = McpHandlerUtils::GetPlayOrEditorWorld();
        if (ContextWorld)
        {
            const UPackage* WorldPackage = ContextWorld->GetOutermost();
            WorldName = WorldPackage ? WorldPackage->GetName() : ContextWorld->GetName();
            bTransientWorld = WorldName.StartsWith(TEXT("/Temp/"));
        }

        EffectiveResult = McpBuildEnrichedResponseResult(Result, WorldName, bTransientWorld, Captured);
        McpChangeWatch::AddWarnings(RequestId, EffectiveResult);
        const bool bUndoKnown = McpUndoLedger::Describe(RequestId, EffectiveResult);
        McpChangeJournal::AddUserChangeWarning(RequestId, EffectiveResult);
        McpChangeJournal::AddRestartNotice(RequestId, EffectiveResult);
        McpValidateDelta::AddWarnings(RequestId, EffectiveResult);
        const bool bEarlier = EffectiveResult->HasField(TEXT("changedPackages")); // in brackets of this call before these, whose undo steps are counted
        McpChangeJournal::AddChangedPackages(RequestId, EffectiveResult);
        // A request that changed assets and left no undo step says so. Silent, its reply read as undoable like any
        // other: a component added to a Blueprint was once edited outside any transaction, and the undo sent after
        // it took back the variable the call before had added. A new asset is the plain case: undo deletes none. One whose
        // undo step held all it did and kept none set what was there already.
        if (bUndoKnown && EffectiveResult->HasField(TEXT("changedPackages")) && !EffectiveResult->HasField(TEXT("undo")))
        {
            const bool bOutside = bEarlier || McpChangeJournal::ChangedOutsideUndo(McpChangeJournal::JournalState().WarnUntil).Num() > 0;
            const TSharedRef<FJsonObject> Undo = MakeShared<FJsonObject>();
            Undo->SetBoolField(TEXT("undoable"), false);
            Undo->SetStringField(TEXT("reasonCode"), bOutside ? TEXT("NO_UNDO_STEP") : TEXT("NOTHING_CHANGED"));
            Undo->SetStringField(TEXT("reason"), FString(bOutside ? TEXT("This call changed assets outside any undo step") : TEXT("What this call set matched what was there, so it left no undo step"))
                + TEXT(": control_editor undo would revert the call before it."));
            EffectiveResult->SetObjectField(TEXT("undo"), Undo);
        }
        // A play world paused by the game (a title screen, a pause menu) or by control_editor pause moves nothing: a
        // character moved into it stayed in the air where it was put, which read as broken gravity.
        if (ContextWorld && ContextWorld->IsPlayInEditor() && ContextWorld->IsPaused())
        {
            EffectiveResult->SetBoolField(TEXT("gamePaused"), true);
        }
    }
    // A reply sent after its handler returned (explore_level's, from a ticker) can be the client's first successful one too.
    else if (bSuccess) { EffectiveResult = McpChangeJournal::WithRestartNotice(RequestId, EffectiveResult); }
    // A client this reply tells of an editor restart is told once it reaches it: a cancelled or expired call's never does.
    const TFunction<void(bool)> NoticeReached = McpChangeJournal::RestartNoticeOutcome(RequestId);
    // What the call expects (options.expect) is judged once its own warnings are in; a failed call judges nothing.
    if (bSuccess) { McpContracts::AddExpectations(RequestId, EffectiveResult); }
    else { McpContracts::Forget(RequestId); McpChangeWatch::Forget(RequestId); }
    // Told after expect has judged: noWarnings asks what is wrong with a call, not how long it took. A reply sent later held
    // the game a frame at a time.
    const bool bHoldsTheEditor = bSuccess && bProcessingAutomationRequest && !EngineWire::GetInFlightAction().IsEmpty();
    if (bHoldsTheEditor) { McpHandlerUtils::AppendWarning(EffectiveResult, McpPlaySession::HeldThePlayer(FMcpInflightLedger::Get().SecondsSinceCall())); }
    if (bSuccess && EffectiveResult.IsValid()) { McpHandlerUtils::AppendWarning(EffectiveResult, McpLowMemory::Warning()); }
    // Nothing is wrong in the editor, so it is told after expect as well, and once an editor session for each plugin.
    static TSet<FString> PluginsTold;
    if (bSuccess && EffectiveResult.IsValid()) { McpHandlerUtils::AppendWarning(EffectiveResult, McpShipReadiness::SavedForLeftOut(RequestId, PluginsTold)); }

    // Dozens of dispatch wrappers hand the handler's `error` sentence straight
    // to the ErrorCode parameter, so a failure rendered as
    // `Error [Parent component not found: X]: execute failed` - the message in
    // the code slot and a placeholder in the message slot. Normalizing at the
    // one funnel every response passes through fixes all of them at once.
    if (!bSuccess && !LooksLikeErrorCode(EffectiveErrorCode))
    {
        if (EffectiveMessage.IsEmpty()) { EffectiveMessage = EffectiveErrorCode; }
        EffectiveErrorCode.Reset();
    }
    if (!bSuccess)
    {
        EffectiveMessage = SanitizeEngineErrorForResponse(EffectiveMessage);
        FScopeLock Lock(&ErrorCaptureMutex);
        McpAppendPieRefusalHint(EffectiveMessage, bProcessingAutomationRequest && McpHandlerUtils::IsPlaySessionRunning(), CurrentErrorCapture.ErrorMessages);
    }
    // A path-restricted caller not given the level open in the editor, or the editor's windows, is told why.
    if (bWithheld) { McpWriteBarrier::ExplainWithheld(bSuccess, EffectiveMessage, EffectiveErrorCode, EffectiveResult); }
    // What a path-restricted caller is told stays inside its paths, whatever the handler and the enrichment above put in.
    if (HeldCaller) { McpReplyScope::Confine(*HeldCaller, RequestId, EffectiveMessage, EffectiveResult); }

    // The registry wins over CurrentRequestOrigin because it is the only source
    // still true for a DEFERRED reply: ProcessAutomationRequest's ON_SCOPE_EXIT
    // resets the global to WebSocket, so a handler answering from an
    // AsyncTask/timer/delegate reached this line with it already cleared, and
    // every native /mcp response from such a handler went down the WebSocket
    // path, was dropped, and hung the caller until the 300s SSE sweeper.
    ERequestOrigin RecordedOrigin = ERequestOrigin::WebSocket;
    const ERequestOrigin EffectiveOrigin = FMcpRequestOriginRegistry::Get().Resolve(RequestId, RecordedOrigin)
        ? RecordedOrigin
        : (Origin == ERequestOrigin::WebSocket ? CurrentRequestOrigin : Origin);
    // Released here: the single funnel every delivered response passes through.
    FMcpRequestOriginRegistry::Get().Forget(RequestId);
    // Bounded terminal in the single response funnel, before the
    // transport branch. Persist inline ONLY on the game thread (deferred
    // replies coalesce to the next game-thread persist); the native branch
    // below RETURNS, so this must precede it.
    FMcpDiagnosticsSnapshot::Get().RecordTerminal(RequestId, bSuccess ? TEXT("success") : EffectiveErrorCode.IsEmpty() ? TEXT("failure") : EffectiveErrorCode);
    if (IsInGameThread()) { FMcpDiagnosticsSnapshot::Get().PersistCurrent(); }
    // A response goes to its originator (the Origin parameter, possibly resolved
    // via the CurrentRequestOrigin global for WebSocket-originated calls), never
    // to the Native HTTP transport because its RequestId matches a Native pending
    // request: on a collision the response would leak to the wrong transport.
    if (EffectiveOrigin == ERequestOrigin::NativeHTTP && NativeTransport)
    {
        // This branch RETURNS, so it never reaches the connection manager that
        // closes the interval for a WebSocket reply. Without this call the
        // interval opened at queue admission is never closed and a native-only
        // deployment scrapes permanently empty counters. Recorded BEFORE the
        // delivery attempt so a dropped delivery is still counted, and only the
        // bounded error CODE is forwarded - EffectiveMessage routinely carries
        // asset paths and object names. Through the connection manager, which also drops
        // the action it recorded at dispatch: calling the registry directly left one
        // ActiveRequestActions entry behind per native request, for the editor's lifetime.
        if (ConnectionManager.IsValid())
        {
            ConnectionManager->RecordAutomationTelemetry(RequestId, bSuccess, FString(), EffectiveErrorCode);
        }
        else
        {
            FMcpInflightLedger::Get().Done(RequestId);
            FMcpTelemetryRegistry::Get().EndRequest(
                RequestId,
                bSuccess ? TEXT("success") : TEXT("failure"),
                EffectiveErrorCode);
        }
        if (!NativeTransport->CompletePendingRequest(
                RequestId,
                bSuccess,
                EffectiveMessage,
                EffectiveResult,
                EffectiveErrorCode, NoticeReached))
        {
            UE_LOG(
                LogEngineWireSubsystem,
                Warning,
                TEXT("Native HTTP response for %s dropped — request already expired or unknown"),
                *RequestId);
        }
        return;
    }
    // Whether a socket took the reply with the notice in it: a client gone before it came hears of the restart later.
    bool bSent = false;
    if (ConnectionManager.IsValid())
    {
        // The masking native receipts get (McpNativeReceiptRedaction): a credential a handler echoed never leaves on
        // the bridge either.
        if (EffectiveResult.IsValid()) { McpMaskSecretsDeep(EffectiveResult); }
        bSent = ConnectionManager->SendAutomationResponse(
            TargetSocket,
            RequestId,
            bSuccess,
            EffectiveMessage,
            EffectiveResult,
            EffectiveErrorCode);
    }
    if (NoticeReached) { NoticeReached(bSent && McpChangeJournal::CarriesRestartNotice(EffectiveResult)); }
}

void UEngineWireSubsystem::SendAutomationError(
    TSharedPtr<FMcpBridgeWebSocket> TargetSocket,
    const FString& RequestId,
    const FString& Message,
    const FString& ErrorCode)
{
    const FString ResolvedError = ErrorCode.IsEmpty() ? TEXT("AUTOMATION_ERROR") : ErrorCode;
    // A batch step's failure is data in the batch's own reply; logged, the outer request's warning
    // capture repeated it under warnings beside the batch's own list of misses.
    if (!FMcpResponseCaptureRegistry::Get().IsCapturing(RequestId))
    {
        UE_LOG(LogEngineWireSubsystem, Warning, TEXT("Automation request failed (%s): %s"),
               *ResolvedError, *EngineWireSubsystemResponse::SanitizeForLog(Message));
    }
    SendAutomationResponse(TargetSocket, RequestId, false, Message, nullptr, ResolvedError);
}

void UEngineWireSubsystem::SendProgressUpdate(
    const FString& RequestId,
    float Percent,
    const FString& Message,
    bool bStillWorking,
    ERequestOrigin /*Origin*/)
{
    EngineWire::ReportInFlightProgress(RequestId, Percent, Message);
    // Each transport only writes to a request it holds, so both are told: routing by Origin starved a native
    // client whenever a handler left Origin at its WebSocket default (the thumbnail and LOD handlers did).
    if (NativeTransport)
    {
        NativeTransport->SendSSEProgressUpdate(RequestId, Percent, Message);
    }
    if (ConnectionManager.IsValid())
    {
        ConnectionManager->SendProgressUpdate(RequestId, Percent, Message, bStillWorking);
    }
}

