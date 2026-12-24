#include "MCP/Transport/McpNativeTransportPrivate.h"
#include "Core/Requests/McpInflightLedger.h"
#include "Foundation/Diagnostics/McpDiagnosticsSnapshot.h"

FMcpNativeTransport::ESessionValidationResult FMcpNativeTransport::ValidateSession(
	const FString& SessionId, const FMcpCapabilityPrincipal& Caller, FString& OutError)
{
	if (SessionId.IsEmpty())
	{
		OutError = TEXT("Missing Mcp-Session-Id header");
		return ESessionValidationResult::Missing;
	}

	{
		FScopeLock Lock(&SessionMutex);
		double* LastActivity = ActiveSessions.Find(SessionId);
		if (!LastActivity)
		{
			OutError = McpSessionExpiredMessage;
			return RehydrateColdBootSessionLocked(SessionId, Caller) ? ESessionValidationResult::Valid : ESessionValidationResult::Invalid;
		}

		const double Now = FPlatformTime::Seconds();
		if (Now - *LastActivity <= SessionTimeoutSeconds)
		{
			*LastActivity = Now;
			if (FSessionRateState* State = SessionRateStates.Find(SessionId))
			{
				State->bHasClientActivity = true;
			}
			return ESessionValidationResult::Valid;
		}

		ForgetSessionLocked(SessionId);
	}
	CloseSessionConnections(SessionId);
	OutError = McpSessionExpiredMessage;
	return ESessionValidationResult::Invalid;
}

int32 FMcpNativeTransport::GetSessionValidationStatusCode(ESessionValidationResult Result)
{
	switch (Result)
	{
	case ESessionValidationResult::Missing:
		return 400;
	case ESessionValidationResult::Invalid:
		return 404;
	case ESessionValidationResult::Valid:
	default:
		return 200;
	}
}

void FMcpNativeTransport::TouchSession(const FString& SessionId)
{
	if (SessionId.IsEmpty())
	{
		return;
	}
	FScopeLock Lock(&SessionMutex);
	double* LastActivity = ActiveSessions.Find(SessionId);
	if (LastActivity)
	{
		*LastActivity = FPlatformTime::Seconds();
	}
}

void FMcpNativeTransport::MarkSessionInitializationComplete(
	const FString& SessionId)
{
	FScopeLock Lock(&SessionMutex);
	if (FSessionRateState* State = SessionRateStates.Find(SessionId))
	{
		State->InitializationCompletedAt = FPlatformTime::Seconds();
	}
}

bool FMcpNativeTransport::ConsumeSessionRequestBudget(
	const FString& SessionId, bool bToolCall, FString& OutError, int32* OutRetryAfterSeconds)
{
	FScopeLock Lock(&SessionMutex);
	FSessionRateState* State = SessionRateStates.Find(SessionId);
	if (!State)
	{
		OutError = McpSessionExpiredMessage;
		return false;
	}
	return ConsumeClientRequestBudgetLocked(
		State->ClientRateKey, bToolCall, OutError, OutRetryAfterSeconds);
}

bool FMcpNativeTransport::ConsumeClientRequestBudgetLocked(
	const FString& ClientRateKey, bool bToolCall, FString& OutError, int32* OutRetryAfterSeconds)
{
	const double Now = FPlatformTime::Seconds();
	FClientRateState& State = ClientRateStates.FindOrAdd(ClientRateKey);
	if (State.WindowStart <= 0.0 ||
		Now - State.WindowStart >= SessionRateWindowSeconds)
	{
		State.WindowStart = Now;
		State.RequestCount = 0;
		State.ToolCallCount = 0;
	}
	State.LastActivity = Now;
	// Read the rate limit caps from project settings so they are user-tunable
	// via Edit > Project Settings > Plugins > EngineWire. A value
	// of 0 disables that cap (per-cap), so users can opt out of either limit
	// independently. Falls back to the hardcoded constants if settings are
	// unavailable (e.g. in a unit test environment).
	const UEngineWireSettings* RateSettings =
		GetDefault<UEngineWireSettings>();
	const int32 RequestsCap = RateSettings
		? RateSettings->MaxClientRequestsPerMinute
		: MaxClientRequestsPerMinute;
	const int32 ToolCallsCap = RateSettings
		? RateSettings->MaxClientToolCallsPerMinute
		: MaxClientToolCallsPerMinute;
	const bool bRequestsFull = RequestsCap > 0 && State.RequestCount >= RequestsCap;
	if (bRequestsFull || (bToolCall && ToolCallsCap > 0 && State.ToolCallCount >= ToolCallsCap))
	{
		// The cap, the setting that raises it and the wait: a bare "limit reached" left a client looping on retries.
		const int32 RetryAfter = FMath::Max(1, FMath::CeilToInt(SessionRateWindowSeconds - (Now - State.WindowStart)));
		OutError = FString::Printf(TEXT("Native MCP client rate limit reached: %d %s a minute (EngineWire setting %s). Retry in %d s."),
			bRequestsFull ? RequestsCap : ToolCallsCap, bRequestsFull ? TEXT("requests") : TEXT("tool calls"),
			bRequestsFull ? TEXT("MaxClientRequestsPerMinute") : TEXT("MaxClientToolCallsPerMinute"), RetryAfter);
		if (OutRetryAfterSeconds)
		{
			*OutRetryAfterSeconds = RetryAfter;
		}
		return false;
	}
	++State.RequestCount;
	if (bToolCall)
	{
		++State.ToolCallCount;
	}
	return true;
}

bool FMcpNativeTransport::QueueAutomationRequestForSession(
	const FString& SessionId, const FString& RequestId,
	const FString& DispatchAction,
	const TSharedPtr<FJsonObject>& Arguments,
	bool& bOutSessionActive,
	EAutomationQueueRejection& OutRejection,
	const TMap<EMcpStateKind, int64>& ExpectedRevisions)
{
	OutRejection = EAutomationQueueRejection::None;
	bOutSessionActive = false;
	if (!Subsystem)
	{
		return false;
	}

	FScopeLock SessionLock(&SessionMutex);
	if (bStopping.load())
	{
		return false;
	}
	bOutSessionActive = ActiveSessions.Contains(SessionId);
	if (!bOutSessionActive)
	{
		return false;
	}
	// A game thread that may never come back (a hang) is refused with a typed code. One held by another call of this server
	// comes back: 186 of 197 such refusals fell within a minute and had to be sent again, so the request waits in the queue,
	// answered with its task when that takes long. So it does before the editor's first frame, while its level still opens
	// (a dialog up meanwhile answers it, McpModalRefusal.cpp). A call that answers later holds it too, outside any handler: an
	// import built its meshes for half a minute, and the call beside it was refused after 15 s.
	FString Later;
	double LaterSeconds = 0.0;
	const bool bOwnCall = !EngineWire::GetInFlightAction().IsEmpty() || FMcpInflightLedger::Get().NewestWaiting(Later, LaterSeconds);
	const int32 StallSeconds = bOwnCall ? UEngineWireSubsystem::OwnCallStallSeconds : UEngineWireSubsystem::GameThreadStallSeconds;
	const double Heartbeat = LastGameThreadHeartbeat.load(); if (GFrameCounter > 0 && Heartbeat > 0.0 && FPlatformTime::Seconds() - Heartbeat > StallSeconds) { OutRejection = EAutomationQueueRejection::GameThreadStalled; return false; }
	// A native request carries no socket, so the MCP session id is the
	// only thing that keeps its queue fairness lane and per-session cap distinct
	// from every other session's. The rejection is surfaced so the /mcp surface
	// can answer each refusal with its precise typed code.
	const EAutomationQueueRejection Rejection =
		Subsystem->QueueAutomationRequest(
			RequestId, DispatchAction, Arguments, nullptr,
			ERequestOrigin::NativeHTTP,
			ExpectedRevisions,
			FString(TEXT("native:")) + SessionId);
	OutRejection = Rejection;
	return Rejection == EAutomationQueueRejection::None;
}

// Bounded first-close-wins dedupe set, file-local (compressed form
// keeps this file inside the 250 pure-line ceiling). ClaimSessionClose returns
// true at most once per session WHILE the id is retained in the 128-close
// window; a re-close of an EVICTED id double-counts by design (documented
// bounded approximation - never a global closed<=created claim). No
// ActiveSessions.Contains gate: every caller pre-removes under SessionMutex.
namespace { FCriticalSection SessionCloseLock; TArray<FString> ClosedSessionIds;
bool ClaimSessionClose(const FString& Id) { FScopeLock Lock(&SessionCloseLock);
if (ClosedSessionIds.Contains(Id)) { return false; }
ClosedSessionIds.Add(Id); if (ClosedSessionIds.Num() > 128) { ClosedSessionIds.RemoveAt(0); } return true; } }

void FMcpNativeTransport::CloseSessionConnections(const FString& SessionId)
{
	if (SessionId.IsEmpty())
	{
		return;
	}

	// Dedupe the RECORD with the bounded first-close-wins set (claim once
	// while retained); the teardown below still runs on every call - it is
	// idempotent. The record is memory-only here; the disk write is deferred.
	if (ClaimSessionClose(SessionId)) { FMcpDiagnosticsSnapshot::Get().RecordSessionClosed();
	FMcpDiagnosticsSnapshot::PersistCurrentAsync(); }

	{
		FScopeLock Lock(&LogEventSubscriptionsMutex);
		LogEventSubscribedSessions.Remove(SessionId);
		ChangesSubscribedSessions.Remove(SessionId);
	}

	TArray<TSharedPtr<FNotificationStream>> NotificationStreamsToClose;
	{
		FScopeLock Lock(&NotificationStreamsMutex);
		for (auto It = NotificationStreams.CreateIterator(); It; ++It)
		{
			const TSharedPtr<FNotificationStream>& Stream = It.Value();
			if (Stream.IsValid() && Stream->SessionId == SessionId)
			{
				NotificationStreamsToClose.Add(Stream);
				It.RemoveCurrent();
			}
		}
	}
	for (const TSharedPtr<FNotificationStream>& Stream :
		NotificationStreamsToClose)
	{
		Stream->bMarkedForRemoval.store(true);
		CloseNotificationStream(Stream);
	}

	TArray<TPair<FString, TSharedPtr<FSSEConnection>>> PendingCallsToClose;
	{
		FScopeLock Lock(&SSEConnectionsMutex);
		for (auto It = SSEConnections.CreateIterator(); It; ++It)
		{
			const TSharedPtr<FSSEConnection>& Connection = It.Value();
			// A call already answered as a task outlives its session: its client was handed a taskId to read later
			// (manage_tools get_task_result), so the work goes on and its outcome is kept, ended only by its lifetime.
			if (Connection.IsValid() && Connection->SessionId == SessionId && !Connection->bAnsweredRunning.load())
			{
				PendingCallsToClose.Emplace(It.Key(), Connection);
				It.RemoveCurrent();
			}
		}
	}

	TArray<FString> RequestIds;
	RequestIds.Reserve(PendingCallsToClose.Num());
	for (const TPair<FString, TSharedPtr<FSSEConnection>>& Entry :
		PendingCallsToClose)
	{
		RequestIds.Add(Entry.Key);
	}
	if (Subsystem && !RequestIds.IsEmpty())
	{
		Subsystem->CancelAutomationRequests(RequestIds);
	}

	for (const TPair<FString, TSharedPtr<FSSEConnection>>& Entry :
		PendingCallsToClose)
	{
		const TSharedPtr<FSSEConnection>& Connection = Entry.Value;
		Connection->bMarkedForRemoval.store(true);
		FScopeLock WriteLock(&Connection->WriteMutex);
		CloseSocket(Connection->Socket);
	}
}

// ─── Helpers ────────────────────────────────────────────────────────────────

int32 FMcpNativeTransport::GetActiveSessionCount() const
{
	FScopeLock Lock(&SessionMutex);
	return ActiveSessions.Num();
}

void FMcpNativeTransport::SendSessionExpired(const TSharedPtr<FJsonValue>& Id, FSocket* ClientSocket, const FString& CorsOrigin)
{
	SendAndClose(ClientSocket, 404, TEXT("application/json"),
		FMcpJsonRpc::BuildError(Id, FMcpJsonRpc::ErrorInvalidRequest, McpSessionExpiredMessage), {}, CorsOrigin);
}
