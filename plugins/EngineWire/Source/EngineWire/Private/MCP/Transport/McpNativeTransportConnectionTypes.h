// McpNativeTransportConnectionTypes.h — connection/stream state owned by the transport
//
// These three structs are the per-connection state the native transport tracks:
// one parsed request, one in-flight tools/call SSE stream, one persistent
// notification stream. They live at file scope (not nested in
// FMcpNativeTransport) so the transport's own translation units can name them
// from file-scope helpers, and so the transport header stays within the plugin's
// 250 pure-line ceiling.

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include <atomic>

class FSocket;

/** Parsed HTTP request (minimal — only POST/DELETE /mcp). */
struct FParsedHttpRequest
{
	FString Method;      // "GET", "POST", or "DELETE"
	FString Path;        // "/mcp"
	FString Body;
	FString SessionId;   // from Mcp-Session-Id header
	FString Accept;      // from Accept header
	FString CapabilityToken;  // from X-MCP-Capability-Token header
	FString Origin;      // from Origin header for browser CORS validation
	FString ProtocolVersion;  // from MCP-Protocol-Version header (post-initialize)
	FString McpMethod;   // from Mcp-Method header (2026-07-28)
	FString McpName;     // from Mcp-Name header (2026-07-28), as sent
	FString Query;       // the request-target after '?', undecoded (Path is the part before it)
	FString Host;        // from Host header
	FString Authorization;  // from Authorization header, as sent
	FString ContentType; // from Content-Type header
	FString ClientLabel; // from X-MCP-Client-Label header, as sent (McpClientLabel)
	bool bForwarded = false;  // a proxy's forwarding header came with it (X-Forwarded-*, Forwarded, CF-Connecting-IP...)
	int32 ContentLength = 0;
};

/** The session bookkeeping the transport keeps per session and per client (rate windows). An app signed in from
 *  outside has one rate window for all its sessions, keyed by its principal alone (McpRemoteClientRateKey). */
struct FMcpNativeSessionRateState
{
	double InitializationCompletedAt = 0.0;
	bool bHasClientActivity = false;
	FString ClientRateKey;
	// The admission number of its latest tools/call (FMcpNativeTransport::CallAdmissions), set under SessionMutex.
	uint64 LastCallSeq = 0;
};
struct FMcpNativeClientRateState
{
	double WindowStart = 0.0;
	double LastActivity = 0.0;
	int32 RequestCount = 0;
	int32 ToolCallCount = 0;
};

/** Active SSE streaming connection for a tools/call request. */
struct FSSEConnection
{
	FSocket* Socket = nullptr;
	TSharedPtr<FJsonValue> JsonRpcId;
	double StartTime = 0.0;
	double TimeoutSeconds = 300.0;
	// TimeoutSeconds is an IDLE budget, not a total one. It used to be measured
	// from StartTime, so a healthy 16-minute Fab import was killed at 300s and
	// reported as a failure after the work had already succeeded -- the caller
	// was told to retry something that was done. CleanupStaleRequests runs on
	// the game thread and heartbeats live requests, so a handler that truly
	// wedges the editor stops the heartbeat and still trips the idle budget.
	double LastProgressTime = 0.0;
	// Hard ceiling so an async handler that never calls back cannot hang on
	// forever just because the editor keeps ticking.
	double MaxLifetimeSeconds = 3600.0;
	// A get_task_result held for its waitSeconds: when it is answered at the latest (0: a tasks/result, held to the end).
	double AnswerBy = 0.0;
	// Highest progress reported so far, so heartbeats and late writers can
	// never send a lower value than the client has already seen.
	float LastProgressPercent = 0.0f;
	// The last progress message, kept once the handler has returned and its work goes on (a cook, a lighting build):
	// nothing is in flight then, so this is what a poll of the task says it is doing. Guarded by SSEConnectionsMutex.
	FString LastProgressMessage;
	FString ToolName;
	FString SessionId;  // for touching ActiveSessions during long-running calls
	FString Principal;  // the session's principal when the call came in: a call answered as a task may outlive the session
	// That principal's own client and content path prefixes: what is said of the call outside its request (a queue refusal,
	// a timeout, the task answer) is still said to a caller held to those paths.
	FString Client;
	TArray<FString> CallerPathPrefixes;
	FCriticalSection WriteMutex;  // protects socket writes from GameThread
	std::atomic<bool> bMarkedForRemoval{false};  // set by failed writes, checked by CleanupStaleRequests
	// Set by HandleCancelledNotification UNDER SSEConnectionsMutex when the
	// client cancels this in-flight request via notifications/cancelled. Read
	// by CompletePendingRequest (under/after SSEConnectionsMutex) to suppress
	// the late response race-safely: because both paths serialize on
	// SSEConnectionsMutex, the flag is the happens-before boundary, closing
	// the window where the completion could check CancelledInternalRequestIds
	// before HandleCancelledNotification populated it.
	std::atomic<bool> bCancelled{false};
	std::atomic<bool> bProgressWritePending{false};
	// Set once AnswerStillRunning has answered the client and closed its socket while the work goes on. The entry
	// stays until the work completes, so that completion still settles the idempotency slot; nothing is written.
	std::atomic<bool> bAnsweredRunning{false};
	// Client-supplied _meta.progressToken, echoed verbatim (type-preserving)
	// in notifications/progress so the client can correlate streamed progress.
	TSharedPtr<FJsonValue> ProgressToken;
	bool bHasProgressToken = false;
	// Canonical key of JsonRpcId (the client's tools/call id) used to
	// correlate notifications/cancelled requestId -> this inflight request.
	FString ClientRequestIdKey;
	// Canonical capability this call resolved to, plus its declared output
	// schema. Set only for gateway execute calls; CompletePendingRequest uses
	// them to validate the handler result and build the semantic receipt.
	FString CapabilityId;
	FString CorrelationId;
	// External MCP request id (canonicalized num:/str:), client
	// idempotency key, and request start time, threaded onto the completed
	// receipt so an async success/error carries the join keys a synchronous one does.
	FString RequestId;
	FString IdempotencyId;
	// Set only when this request claimed a fresh idempotency slot; the completion
	// funnel settles that slot (Complete on success, Abandon otherwise).
	FString IdempotencySlot;
	double RequestStartSeconds = 0.0;
	TSharedPtr<FJsonObject> OutputSchema;
	// The dispatched arguments, so a refusal can hand back a call built from them
	// (ACTOR_NOT_FOUND names the actorName that missed).
	TSharedPtr<FJsonObject> Arguments;
	// Warnings the gateway found before dispatch, added to the receipt.
	TArray<FString> GatewayWarnings;
	// resolvedFromAlias / migratedFrom of the request (FMcpReceiptContext::Provenance).
	TSharedPtr<FJsonObject> Provenance;
	// A 2026-07-28 call (McpModern::Current() at dispatch): its result carries resultType, and with the tasks
	// extension a call still open at the client's time limit answers a task the client polls.
	bool bModern = false;
	bool bTasks = false;
	// Who may page through the result if it is too large for one reply (FMcpReceiptContext::PageOwner).
	TSharedPtr<struct FMcpPageOwner> PageOwner;
	// options.aggregate of the call (FMcpReceiptContext::Aggregate).
	TSharedPtr<FJsonObject> Aggregate;
	// options.select / omit of the call (FMcpReceiptContext::Shape).
	TSharedPtr<FJsonObject> Shape;
	// The call's validated params (FMcpReceiptContext::Params).
	TSharedPtr<FJsonObject> Params;
};

/** A subscriber's place in ue://changes: the prefixes its grant holds it to (none: every caller's changes count) and the
 *  number it last heard of (McpChangeJournal::MovesFor), so a caller held to paths hears only of changes inside them. */
struct FMcpChangesHeard
{
	TArray<FString> Prefixes;
	int64 Moves = 0;
};

/** Persistent SSE notification stream (GET /mcp). */
struct FNotificationStream
{
	FSocket* Socket = nullptr;
	FString SessionId;
	FString StreamId;
	double StartTime = 0.0;
	// Non-atomic: written once in HandleGetMcp before the stream is published into
	// NotificationStreams (that publish establishes the happens-before), then
	// read/written only by the keepalive thread (RunKeepaliveLoop).
	double LastKeepaliveTime = 0.0;
	FCriticalSection WriteMutex;
	std::atomic<bool> bReady{false};
	std::atomic<bool> bMarkedForRemoval{false};
	// A subscriptions/listen answer instead of GET /mcp: the listen request's id, stamped on all it carries; whether it
	// asked for ue://changes, and where it last heard the journal stood (keepalive thread, under the stream map).
	TSharedPtr<FJsonValue> ListenId;
	bool bListenChanges = false;
	FMcpChangesHeard Changes;
	// Opened through the remote door: remote apps hold at most half the streams (FMcpNativeTransport::RemoteStreamsFull).
	bool bRemote = false;
};
