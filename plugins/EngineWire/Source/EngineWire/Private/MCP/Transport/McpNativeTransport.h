#pragma once

#include "CoreMinimal.h"
#include "HAL/Runnable.h"
#include "Dom/JsonValue.h"
#include "MCP/DynamicTools/McpDynamicToolManager.h"
#include "MCP/Tasks/McpTaskStore.h"
#include "Async/Future.h"
#include <atomic>
#include "MCP/Transport/McpNativeTransportIOPool.h"
#include "MCP/Transport/McpNativeTransportConnectionTypes.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/McpLiveStateRevisions.h"

struct FMcpReceiptContext;
struct FMcpJsonRpcRequest;

class UEngineWireSubsystem;
class FMcpRemoteDoor;
class FSocket;
class FRunnableThread;
class FEvent;
class ISocketSubsystem;
// Forward-declared so the admission call can surface the precise queue
// rejection; the full enum comes from EngineWireSubsystem.h in every
// .cpp that reads/writes it.
enum class EAutomationQueueRejection : uint8;

/**
 * Native MCP Streamable HTTP transport with SSE streaming.
 * Raw socket HTTP server speaking JSON-RPC 2.0 (MCP protocol 2025-11-25;
 * negotiates 2025-06-18 / 2025-03-26). Validates the MCP-Protocol-Version
 * header on every post-initialize request.
 * SSE streaming for tools/call — progress notifications + final result.
 * Runs alongside existing WebSocket transport — on unless the bEnableNativeMCP setting is turned off.
 */
class FMcpNativeTransport : public FRunnable
{
public:
	explicit FMcpNativeTransport(UEngineWireSubsystem* InSubsystem);
	~FMcpNativeTransport();

	/** Start HTTP server on given host:port. Returns false on failure. */
	bool Start(int32 Port, const FString& PluginDir, bool bLoadAllTools = false,
		const FString& InUserInstructions = TEXT(""),
		const FString& InListenHost = TEXT("127.0.0.1"),
		bool bInAllowNonLoopback = false);

	/** Shut down HTTP server, stop accept thread, close all SSE connections. */
	void Shutdown();

	/** Status accessors for UI. */
	bool IsRunning() const { return Thread != nullptr && !bStopping.load(); }
	int32 GetListenPort() const { return ListenPort; }
	int32 GetActiveSessionCount() const;
	/** Which tool groups are enabled: what gateway validation checks a script's steps against. */
	const FMcpDynamicToolManager& GetToolManager() const { return ToolManager; }

	/**
	 * Complete a pending SSE request with the handler's result.
	 * Writes final JSON-RPC result as SSE event, then closes the connection.
	 * Called from Subsystem::SendAutomationResponse when Socket==nullptr.
	 * Returns true if a pending request was found and completed.
	 * OnReached (a reply that told its client of an editor restart) learns, on the game thread, whether the reply reached
	 * the client: written to its stream or kept as its task's result, or not (the call cancelled, expired or its stream gone).
	 */
	bool CompletePendingRequest(const FString& RequestId, bool bSuccess, const FString& Message,
		const TSharedPtr<FJsonObject>& Result, const FString& ErrorCode, TFunction<void(bool)> OnReached = nullptr);

	/** Stream progress notification via SSE to the client. */
	void SendSSEProgressUpdate(const FString& RequestId, float Percent, const FString& Message);

	bool SetLogEventSubscriptionForRequest(const FString& RequestId, bool bSubscribed);

	bool HasLogEventSubscribers() const;

	// A log event to each of its LogEventRecipients' streams; the number of streams written.
	int32 BroadcastLogEventNotification(const TSharedPtr<FJsonObject>& Params,
		TFunctionRef<bool(const FMcpCapabilityPrincipal&)> MayRead);

	/** Clean up requests that have exceeded the timeout. Called from Tick. */
	void CleanupStaleRequests();

	// ─── Cancellation (notifications/cancelled) ─────────────────────────────
	// Correlates the client's requestId to the inflight SSE connection, marks it
	// cancelled (so the late response is suppressed) and cancels the underlying
	// automation request. Safe to call for unknown/already-completed ids. The
	// CallerSessionId scopes the cancellation so one session cannot cancel
	// another session's in-flight request.
	void HandleCancelledNotification(const TSharedPtr<FJsonObject>& Params, const FString& CallerSessionId);

	// Dedicated-thread keepalive (immune to GameThread stalls).
	void RunKeepaliveLoop();
	void SweepNotificationKeepalives();
	// Same thread: tells every open tools/call what the editor is doing, and answers one still open near the
	// client's time limit with that and its progress instead of letting it time out.
	void SweepRequestProgress();
	// bCreate: the client asked for a task (2025-11-25 params.task), answered at once with { task } instead of at 27 s.
	void AnswerStillRunning(const FString& RequestId, bool bCreate = false);
	// A call whose client stopped reading before it was answered while Unreal runs it: kept as a task with no answer
	// sent, so its outcome lands in get_task_result and its idempotency slot settles with what it really did.
	void KeepRunningAsTask(const FString& RequestId);

	// FRunnable interface
	virtual bool Init() override { return true; }
	virtual uint32 Run() override;
	virtual void Stop() override;

private:
	friend class FMcpPathGateLogReachTest; friend class FMcpPathGateLateReplyTest; friend class FMcpCancelledWaitingCallTest; friend class FMcpHeldTaskQuestionTest;

	// The subscribed sessions a log event goes to: each with a principal on record (GetSessionPrincipal) that MayRead
	// allows. A session with none (one closing as the event is sent) is sent nothing, never read as one held to no path;
	// one whose principal predates the current authority (StatAuthorityRevision) nothing until its next request.
	TSet<FString> LogEventRecipients(TFunctionRef<bool(const FMcpCapabilityPrincipal&)> MayRead);

	enum class ESessionValidationResult
	{
		Valid,
		Missing,
		Invalid
	};

	// Accept loop: handle one client connection (runs on ThreadPool)
	// bRemote: the connection came through the remote door (the tunnel's port), so it is from the internet.
	void HandleConnection(FSocket* ClientSocket, bool bRemote = false);
	/** Path, door, CORS and token checks before any method runs; false once it has answered and closed the socket. */
	bool AdmitRequest(FSocket* ClientSocket, FParsedHttpRequest& HttpReq);
	/** A connection the remote door accepted: served like a local one, under its own cap. */
	void ServeRemote(FSocket* ClientSocket);

	// Low-level socket helpers
	static bool SendAllBytes(FSocket* Socket, const uint8* Data, int32 Length);
	/** One SSE `message` frame; the caller holds the socket's write mutex. */
	static bool SendSSEFrame(FSocket* Socket, const FString& EventData);
	/** Close, destroy and null a socket; the caller holds whatever guards it. */
	static void CloseSocket(FSocket*& Socket);

	// HTTP parsing and response helpers
	bool ReadHttpRequest(FSocket* Socket, FParsedHttpRequest& OutRequest);
	bool IsCorsEnabled() const;
	bool IsAllowedCorsOrigin(const FString& Origin) const;
	void AppendCorsHeaders(FString& Response, const FString& Origin) const;
	bool SendHttpResponse(FSocket* Socket, int32 StatusCode,
		const FString& ContentType, const FString& Body,
		const TMap<FString, FString>& ExtraHeaders = {},
		const FString& CorsOrigin = FString());
	// Send a response then tear down the client socket (close + destroy). Returns SendHttpResponse result so callers branch on send success.
	// 404 with the JSON-RPC invalid-request error, for a call on a session that is gone.
	void SendSessionExpired(const TSharedPtr<FJsonValue>& Id, FSocket* ClientSocket, const FString& CorsOrigin);
	bool SendAndClose(FSocket* ClientSocket, int32 StatusCode, const FString& ContentType, const FString& Body, const TMap<FString, FString>& ExtraHeaders = {}, const FString& CorsOrigin = FString());
	bool SendSSEHeaders(FSocket* Socket, const FString& SessionId, const FString& CorsOrigin = FString());
	static bool WriteSSEEvent(FSSEConnection& Conn, const FString& EventData);

	// JSON-RPC method handlers (return response body string)
	FString HandleInitialize(const TSharedPtr<FJsonObject>& Params,
		const TSharedPtr<FJsonValue>& Id, const FMcpCapabilityPrincipal& Caller, FString& OutSessionId,
		const FString& ConnectionRemoteAddr);
	// server/discover (MCP 2026-07-28): versions, capabilities, identity and instructions with no session.
	FString HandleServerDiscover(const TSharedPtr<FJsonValue>& Id) const;
	// A 2026-07-28 request (its _meta names the version): no initialize and no session id, served on one implicit
	// session per principal and door that is never shown to the client (Methods/McpNativeTransportModern.cpp).
	void HandleModernRequest(FSocket* ClientSocket, const FParsedHttpRequest& HttpReq, const FMcpJsonRpcRequest& Rpc,
		const FMcpCapabilityPrincipal& Caller);
	// The implicit session's id, admitted by OpenSession when it is not open; empty with OutError when admission refused.
	FString EnsureModernSession(const FMcpCapabilityPrincipal& Caller, FString& OutError);
	// subscriptions/listen (2026-07-28): an SSE answer that stays open, acknowledged first, then told when ue://changes
	// moves; resources/subscribe and unsubscribe (earlier versions) do the same on the session's GET stream. The
	// keepalive thread sends the updates (SweepChangeNotifications); ListenEndFrame closes a listen at shutdown
	// (Methods/McpNativeTransportListen.cpp).
	void HandleSubscriptionsListen(FSocket* ClientSocket, const FParsedHttpRequest& HttpReq, const FMcpJsonRpcRequest& Rpc,
		const FString& SessionId);
	FString HandleResourceSubscription(const FString& Method, const FString& Uri, const TSharedPtr<FJsonValue>& Id,
		const FString& SessionId);
	void SweepChangeNotifications();
	FString ListenEndFrame(const TSharedPtr<FJsonValue>& ListenId) const;
	// The tasks methods (Methods/McpNativeTransportTasks.cpp): 2025-11-25's tasks/get, result, list and cancel for a
	// session (bSpec2025), the extension's tasks/get, cancel and update for a 2026-07-28 request. False for another method.
	bool HandleTaskRequest(const FString& Method, const TSharedPtr<FJsonObject>& Params, const TSharedPtr<FJsonValue>& Id,
		FSocket* Socket, const FString& SessionId, const FString& Origin, bool bSpec2025);
	// Stops a task's work, or drops it from the queue; OutCancelId is cancelled in the subsystem once the caller has
	// answered. bAlwaysEnd: the task ends cancelled even when its running step cannot be interrupted (2025-11-25).
	EMcpTaskCancel CancelTask(const FString& TaskId, const FString& Principal, bool bAlwaysEnd, FString& OutCancelId);
	// Holds a question about a task still working open until the task ends, or for HoldSeconds (0: a tasks/result, to the end).
	void ParkTaskQuestion(const FString& TaskId, const FString& Principal, const TSharedPtr<FJsonValue>& Id, FSocket* Socket,
		const FString& SessionId, const FString& Origin, double HoldSeconds);
	// Answers every question held open for a task that has ended; the keepalive pings the rest and answers those whose
	// time is over (bClose: shutdown).
	void SettleTaskWaiters(const FString& TaskId);
	void SweepTaskWaiters(bool bClose = false);
	// What the editor is doing for this request: the handler in flight, else what its work last reported.
	FString WorkOf(const FString& RequestId) const;
	FString LiveTaskMessage(const FString& TaskId) const;
	// A tools/call that asked for a task (McpModern::FCall::bCreateTask) but answered at once: kept as an ended task.
	FString AnswerAsTask(const FString& Body);
	// The capabilities and instructions initialize and server/discover share, written into Result; returns serverInfo.
	TSharedPtr<FJsonObject> DescribeServer(const TSharedPtr<FJsonObject>& Result) const;
	FString HandleToolsList(const TSharedPtr<FJsonValue>& Id, const FString& SessionId);
	void HandleToolsCall(const TSharedPtr<FJsonObject>& Params,
		const TSharedPtr<FJsonValue>& Id, FSocket* ClientSocket,
		const FString& SessionId, const FString& CorsOrigin);
	bool TryHandleLocalToolCall(const FString& ToolName, const TSharedPtr<FJsonObject>& Arguments,
		const TSharedPtr<FJsonValue>& Id, FSocket* ClientSocket, const FString& SessionId, const FString& CorsOrigin);
	// manage_tools get_task_result, and cancel_task when OutCancelId is given: a task, for the principal that sent it; no id lists its own.
	TSharedPtr<FJsonObject> DescribeTask(const FString& TaskId, const FString& Principal, FString* OutCancelId = nullptr);

	// Route a tools/call whose name is the 'unreal' gateway tool.
	void HandleGatewayCall(
		const TSharedPtr<FJsonObject>& Params, const TSharedPtr<FJsonValue>& Id,
		FSocket* ClientSocket, const FString& SessionId, const FString& CorsOrigin,
		const TSharedPtr<FJsonValue>& ProgressToken = nullptr);

	// Gateway mode pre-dispatch: route 'unreal' or answer a removed direct tool call.
	void HandleGatewayModePreDispatch(
		const FString& ToolName, const TSharedPtr<FJsonObject>& Arguments,
		const TSharedPtr<FJsonValue>& Id, FSocket* ClientSocket,
		const FString& SessionId, const FString& CorsOrigin,
		const TSharedPtr<FJsonValue>& ProgressToken = nullptr);

	// Canonical execute operation of the 'unreal' gateway tool.
	void HandleGatewayExecute(
		const TSharedPtr<FJsonObject>& Params, const TSharedPtr<FJsonValue>& Id,
		FSocket* ClientSocket, const FString& SessionId, const FString& CorsOrigin,
		const TSharedPtr<FJsonValue>& ProgressToken);

	// Shared SSE streaming + subsystem queue path used by both canonical and
	// gateway execute calls. DispatchAction + Arguments are already resolved.
	// CapabilityId/OutputSchema are supplied only by gateway execute, so the
	// completion path can validate the result and emit a semantic receipt.
	void StreamToolCall(
		const FString& ToolName, const FString& DispatchAction,
		const TSharedPtr<FJsonObject>& Arguments, const TSharedPtr<FJsonValue>& Id,
		FSocket* ClientSocket, const FString& SessionId, const FString& CorsOrigin,
		const TSharedPtr<FJsonValue>& ProgressToken,
		const FString& CapabilityId,
		const TSharedPtr<FJsonObject>& OutputSchema,
		const FMcpReceiptContext& Context);

	// Session validation
	// Session principal. Bound when the session opens (OpenSession) to the principal the request resolved, then
	// re-verified on every later request so a client can never present one token at initialize and a different one
	// afterwards, nor use the session through the other door. GetSessionPrincipal answers the request this thread
	// serves with its own principal (FMcpNativeRequestScope), never with what a concurrent request stored.
	// bOutOnRecord, when given, says whether the session has one (the request this thread serves on it, or the one bound
	// to it): what a stream sent to sessions reads, so a session with none is never taken for one held to no path.
	FMcpCapabilityPrincipal GetSessionPrincipal(const FString& SessionId, bool* bOutOnRecord = nullptr);
	bool VerifySessionPrincipal(const FString& SessionId, const FMcpCapabilityPrincipal& Presented);

	ESessionValidationResult ValidateSession(
		const FString& SessionId, const FMcpCapabilityPrincipal& Caller, FString& OutError);
	bool RehydrateColdBootSessionLocked(
		const FString& SessionId, const FMcpCapabilityPrincipal& Caller);
	static int32 GetSessionValidationStatusCode(ESessionValidationResult Result);
	void TouchSession(const FString& SessionId);
	void MarkSessionInitializationComplete(const FString& SessionId);
	// False with OutError (the cap, its setting and the wait) and, when asked, the seconds until the window resets.
	bool ConsumeSessionRequestBudget(
		const FString& SessionId, bool bToolCall, FString& OutError, int32* OutRetryAfterSeconds = nullptr);
	bool ConsumeClientRequestBudgetLocked(
		const FString& ClientRateKey, bool bToolCall, FString& OutError, int32* OutRetryAfterSeconds = nullptr);
	bool QueueAutomationRequestForSession(
		const FString& SessionId, const FString& RequestId,
		const FString& DispatchAction,
		const TSharedPtr<FJsonObject>& Arguments,
		bool& bOutSessionActive,
		EAutomationQueueRejection& OutRejection,
		const TMap<EMcpStateKind, int64>& ExpectedRevisions =
			TMap<EMcpStateKind, int64>());
	void CloseSessionConnections(const FString& SessionId);
	// Sessions holding an SSE call or a notification stream. MUST be called
	// WITHOUT SessionMutex held: its two collection-mutex scopes are sequential
	// (Notification, then SSE — same relative order as CloseSessionConnections),
	// and no path in this file takes a collection mutex while holding
	// SessionMutex. Without notification streams: only sessions with a call in flight.
	void CollectSessionsWithLiveConnections(TSet<FString>& OutSessionIds, bool bNotificationStreams = true) const;

	// ─── MCP protocol-version negotiation (spec 2025-11-25 lifecycle) ───
	// Negotiate the initialize protocolVersion: echo a supported version, or
	// fall back to the latest supported version for any well-formed (non-empty
	// string) request version. Returns false (with OutError set) when the
	// field is missing, non-string, or empty -> caller emits JSON-RPC -32602.
	bool NegotiateInitializeProtocolVersion(
		const TSharedPtr<FJsonObject>& Params, FString& OutNegotiated,
		FString& OutError);
	// Validate the protocol-version header for a POST/GET request; on failure
	// send HTTP 400 and close the socket. Returns false when the request was
	// rejected (caller must return). bJsonBody selects the 400 body format.
	bool GuardProtocolVersionHeader(
		FSocket* ClientSocket, const FParsedHttpRequest& Req,
		const TSharedPtr<FJsonValue>& Id, bool bJsonBody);

	// Persistent notification stream helpers (GET /mcp)
	void HandleGetMcp(FSocket* ClientSocket, const FString& SessionId,
		const FString& CorsOrigin);
	static bool WriteNotificationEvent(FNotificationStream& Stream, const FString& EventData);
	static bool WriteNotificationKeepalive(FNotificationStream& Stream);
	void CloseNotificationStream(TSharedPtr<FNotificationStream> Stream);
	int32 QueueNotificationEventWrites(
		const TArray<TSharedPtr<FNotificationStream>>& Streams,
		const FString& NotificationJson);

	// ─── MCP primitives ────────────────────────────────
	// Dispatches resources/*, prompts/*, and completion/complete by delegating
	// to the pure primitives, inserted before the ErrorMethodNotFound
	// fallback so an implemented primitive never 404s. Returns true when it
	// handled (or errored) the method. Static capability/project reads are served
	// safely; editor-state URIs return a typed RESOURCE_UNAVAILABLE rather than
	// reading editor APIs from the socket thread.
	bool HandlePrimitiveMethod(
		const FString& Method, const TSharedPtr<FJsonObject>& Params,
		const TSharedPtr<FJsonValue>& Id, FSocket* ClientSocket,
		const FString& SessionId, const FString& CorsOrigin);

	UEngineWireSubsystem* Subsystem;
	FMcpDynamicToolManager ToolManager;
	FMcpTaskStore TaskResults;
	// Questions about a task held open until it ends (task id -> waiter), guarded by SSEConnectionsMutex.
	TMultiMap<FString, TSharedPtr<FSSEConnection>> TaskWaiters;
	int32 ListenPort = 0;

	// Server identity & instructions (loaded from server-info.json + settings)
	FString ServerName = TEXT("unreal-mcp");
	FString ServerVersion;
	FString BaseInstructions;
	FString UserInstructions;

	// Bind configuration
	FString ListenHost = TEXT("127.0.0.1");
	bool bAllowNonLoopback = false;

	// Socket infrastructure
	FSocket* ListenSocket = nullptr;
	FRunnableThread* Thread = nullptr;
	TFuture<void> KeepaliveLoopFuture;  // background keepalive thread (joined in Shutdown)
	FMcpNativeTransportIOPool IOPool; // connection handlers and socket writes (McpNativeTransportIOPool.h)
	FEvent* StopEvent = nullptr;
	FEvent* BindCompleteEvent = nullptr;
	std::atomic<bool> bStopping{false};
	std::atomic<bool> bBindSuccess{false};
	std::atomic<int32> ActiveConnectionCount{0};
	std::atomic<int32> ActiveRemoteCount{0};  // the remote door's share of ActiveConnectionCount
	TUniquePtr<FMcpRemoteDoor> RemoteDoor;  // listens only while remote access is on; synced by the keepalive loop
	std::atomic<int32> PendingAsyncWrites{0};  // tracks in-flight SSE progress/complete writes
	std::atomic<double> LastGameThreadHeartbeat{0.0};  // GameThread cleanup pass timestamp; stale => modal/blocking op
	static constexpr int32 MaxConcurrentConnections = 32;
	static constexpr int32 MaxPendingToolCalls = 16;
	static constexpr int32 MaxPendingToolCallsPerSession = 4;

	// Session state (multi-session, with activity tracking)
	TMap<FString, double> ActiveSessions;  // SessionId → LastActivityTime
	/** Drops every per-session map entry; true when the session was active. Caller holds SessionMutex. */
	bool ForgetSessionLocked(const FString& SessionId);
	// Admits a session for Caller under the caps (McpSessionAdmission::Decide) and binds Caller to it in the same
	// SessionMutex hold, so it counts as what it is from the start. ImplicitId: an implicit session, reused while open
	// (no new slot). Returns the session id, or empty with OutError. Called without SessionMutex held: it takes it, and
	// the collection mutexes between (McpNativeTransportAdmission.cpp).
	FString OpenSession(const FMcpCapabilityPrincipal& Caller, const FString& ClientRateKey, const FString& ImplicitId,
		FString& OutError);
	// tools/call admissions so far (StreamToolCall stamps each on its session's LastCallSeq). Guarded by SessionMutex.
	uint64 CallAdmissions = 0;
	// SessionId → bound principal. The presented token is never stored here.
	TMap<FString, FMcpCapabilityPrincipal> SessionPrincipals;
	using FSessionRateState = FMcpNativeSessionRateState;
	using FClientRateState = FMcpNativeClientRateState;
	TMap<FString, FSessionRateState> SessionRateStates;
	TMap<FString, FClientRateState> ClientRateStates;
	mutable FCriticalSection SessionMutex;

	static constexpr double SessionTimeoutSeconds = 3600.0;  // 1 hour
	static constexpr double SessionRateWindowSeconds = 60.0;
	static constexpr int32 MaxClientRequestsPerMinute = 600;
	static constexpr int32 MaxClientToolCallsPerMinute = 120;

	// Active SSE streaming connections (RequestId → connection)
	TMap<FString, TSharedPtr<FSSEConnection>> SSEConnections;
	mutable FCriticalSection SSEConnectionsMutex;

	// Cancellation (notifications/cancelled): maps the client's JSON-RPC id key
	// to the internal SSE/automation request id, and tracks which internal ids
	// were cancelled so the late completion response is suppressed (not written
	// to the client). Guarded by CancelledRequestsMutex.
	TMap<FString, FString> CancelledClientIdToInternal;  // client id key -> internal request id
	TSet<FString> CancelledInternalRequestIds;            // internal ids to suppress
	// Insertion-order of client-id keys, bounded by a cap constant in
	// Methods/McpNativeTransportCancellation.cpp, so the two maps above can be evicted
	// oldest-first and never grow without limit.
	TArray<FString> CancelledMarkerOrder;
	mutable FCriticalSection CancelledRequestsMutex;

	// Persistent notification streams (GET /mcp — StreamId → stream)
	TMap<FString, TSharedPtr<FNotificationStream>> NotificationStreams;
	mutable FCriticalSection NotificationStreamsMutex;
	TSet<FString> LogEventSubscribedSessions;
	// Sessions that sent resources/subscribe for ue://changes, with where each last heard the journal stood.
	// Guarded by LogEventSubscriptionsMutex, like the log subscriptions.
	TMap<FString, FMcpChangesHeard> ChangesSubscribedSessions;
	mutable FCriticalSection LogEventSubscriptionsMutex;

	// ─── Lock-order convention (audit before adding nested critical sections) ───
	//
	// The transport's global mutexes form a partial order. Nested acquisition is
	// only safe when it follows the documented order; violating it can deadlock
	// against concurrent paths that take the same locks in the opposite order.
	//
	//   1. LogEventSubscriptionsMutex
	//   2. SSEConnectionsMutex
	//   3. NotificationStreamsMutex
	//   4. SessionMutex
	//
	// Rules:
	//   * Never nest SessionMutex INSIDE SSEConnectionsMutex, NotificationStreamsMutex,
	//     or LogEventSubscriptionsMutex. Take SessionMutex first, then release it
	//     before acquiring the other lock (see HandleToolsCall / HandleGetMcp).
	//   * Per-connection WriteMutex (FSSEConnection::WriteMutex and
	//     FNotificationStream::WriteMutex) is taken ONLY after the corresponding
	//     collection mutex is held; it is never acquired before or instead of the
	//     collection mutex. See WriteSSEEvent, WriteNotificationEvent,
	//     WriteNotificationKeepalive.
	//   * CancelledRequestsMutex is taken ONLY after SSEConnectionsMutex and only
	//     ever before a per-connection WriteMutex. It guards the cancellation
	//     sets and is never held while acquiring SSEConnectionsMutex,
	//     NotificationStreamsMutex, or SessionMutex — so it cannot participate in
	//     a lock-order cycle. See HandleCancelledNotification / CompletePendingRequest.
	//   * CloseSessionConnections and CollectSessionsWithLiveConnections are the
	//     only functions that take multiple collection mutexes, always in
	//     sequential non-nested scopes in the same relative order (Notification
	//     → SSE); never combine them with SessionMutex. They are safe because
	//     they run after the session has already been removed from ActiveSessions
	//     by the caller, or (for the collector) before any session lock is taken.

	static constexpr int32 MaxNotificationStreamsPerSession = 4;
	static constexpr int32 MaxTotalNotificationStreams = 16;
	/** Whether a stream opened through the remote door would pass the remote apps' half of the streams. Caller holds
	 *  NotificationStreamsMutex. */
	bool RemoteStreamsFullLocked(const FNotificationStream& Opening) const;
	static constexpr int32 MaxPendingNotificationWrites =
		MaxTotalNotificationStreams * 4;
	static constexpr double NotificationStreamTimeoutSeconds = 3600.0;  // 1 hour
	static constexpr double KeepaliveIntervalSeconds = 30.0;
};
