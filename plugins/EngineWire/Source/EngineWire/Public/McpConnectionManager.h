#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Templates/SharedPointer.h"
#include "Misc/ScopeLock.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/McpLiveStateRevisions.h"

#include <atomic>

class FMcpBridgeWebSocket;
class UEngineWireSettings;

/**
 * Delegate for handling incoming automation requests.
 * Params: RequestId, Action, Payload, RequestingSocket
 */
DECLARE_DELEGATE_FiveParams(FMcpMessageReceivedCallback, const FString&, const FString&, const TSharedPtr<FJsonObject>&, TSharedPtr<FMcpBridgeWebSocket>, const FMcpExpectedRevisions&);

/**
 * Delegate for handling inbound cancel_request frames.
 * Params: RequestId (the automation request id to cancel)
 */
DECLARE_DELEGATE_OneParam(FMcpRequestCancelledCallback, const FString&);

/**
 * Manages WebSocket connections for the EngineWire.
 * Handles listening, connecting, reconnecting, heartbeats, and message dispatching.
 */
class ENGINEWIRE_API FMcpConnectionManager : public TSharedFromThis<FMcpConnectionManager>
{
public:
	FMcpConnectionManager();
	~FMcpConnectionManager();

	void Initialize(const UEngineWireSettings* Settings);
	void Start();
	void Stop();

    /** Sends Message to each log recipient (LogRecipients) still connected: false when none took it. */
    bool SendRawMessageToLogSubscribers(const FString& Message, TFunctionRef<bool(const FMcpCapabilityPrincipal&)> MayRead);
    /** Sends a reply on the socket it is for, or else the one its request came on: false when neither took it. */
    bool SendAutomationResponse(TSharedPtr<FMcpBridgeWebSocket> TargetSocket, const FString& RequestId, bool bSuccess, const FString& Message, const TSharedPtr<FJsonObject>& Result, const FString& ErrorCode);

    /**
     * Send a progress update message to extend request timeout during long operations.
     * Used for heartbeat/keepalive to prevent timeouts while UE is actively working.
     *
     * @param RequestId The request ID being tracked
     * @param Percent Optional progress percent (0-100)
     * @param Message Optional status message
     * @param bStillWorking True if operation is still in progress (prevents stale detection)
     */
    void SendProgressUpdate(const FString& RequestId, float Percent = -1.0f, const FString& Message = TEXT(""), bool bStillWorking = true);

	/**
	 * Content-root reporting. bridge_ack carries the
	 * snapshot (McpBuildContentRootValues); a mount or dismount marks it stale and the
	 * next Tick sends one content_roots_changed automation_event to authenticated sockets.
	 * Public so the automation tests can drive them without opening sockets.
	 */
	void SubscribeContentRootChanges();
	void UnsubscribeContentRootChanges();
	bool HasPendingContentRootsUpdate() const;
	void FlushContentRootsUpdate();
	/**
	 * The change journal moved: Tick sends one changes_moved automation_event (its cursor) to the authenticated
	 * sockets whose principal may read, at most once a second; bridge_ack carries the cursor at connect.
	 */
	void FlushChangesUpdate();

	void SetOnMessageReceived(FMcpMessageReceivedCallback InCallback);
	void SetOnAutomationRequestCancelled(FMcpRequestCancelledCallback InCallback);

	// Request tracking helpers
	int32 GetActiveSocketCount() const;
	// The ports the bridge's server sockets are listening on now (a port another server holds is not among them).
	TArray<int32> GetListeningPorts() const;
	void RegisterRequestSocket(const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket);

	/**
	 * Returns whether the requesting socket is permitted to cancel RequestId.
	 * True when the request is NOT tracked (legacy/untracked path — forwarded
	 * for backward compatibility) or when it IS tracked AND owned by Socket.
	 * False when the request is tracked and owned by a DIFFERENT socket, which
	 * prevents one authenticated client from cancelling another client's
	 * in-flight request. Reads PendingRequestsToSockets under PendingRequestsMutex.
	 */
	bool IsCancelAllowedForSocket(TSharedPtr<FMcpBridgeWebSocket> Socket, const FString& RequestId) const;
	void SetLogSubscription(TSharedPtr<FMcpBridgeWebSocket> Socket, bool bSubscribed);
	bool HasLogSubscribers() const;

	// Telemetry helpers
	void StartRequestTelemetry(const FString& RequestId, const FString& Action);
	void RecordAutomationTelemetry(const FString& RequestId, bool bSuccess, const FString& Message, const FString& ErrorCode);

	bool Tick(float DeltaTime);

private:
	// Allowed access for the focused cancel-scoping automation test.
	friend class FMcpCancelScopeTest;
	friend class FMcpDrainSessionTeardownTest;
	friend class FMcpPathGateLogReachTest;

	// The log subscribers a line goes to: each authenticated socket with a principal on record that MayRead allows. A
	// socket with none on record (its principal forgotten, never bound) is sent nothing: a missing principal read as
	// one held to no path, so a socket told to authenticate again was sent every caller's lines. A socket whose
	// principal predates the current authority (RecentAuthorityRevision) is sent nothing and unsubscribed.
	TArray<TSharedPtr<FMcpBridgeWebSocket>> LogRecipients(TFunctionRef<bool(const FMcpCapabilityPrincipal&)> MayRead);

	void AttemptConnection();

	void HandleConnected(TSharedPtr<FMcpBridgeWebSocket> Socket);
	void HandleClientConnected(TSharedPtr<FMcpBridgeWebSocket> ClientSocket);
	void HandleConnectionError(const FString& Error, TWeakPtr<FMcpBridgeWebSocket> WeakSocket);
	void HandleServerConnectionError(const FString& Error, TWeakPtr<FMcpBridgeWebSocket> WeakSocket);
	void HandleClosed(TSharedPtr<FMcpBridgeWebSocket> Socket, int32 StatusCode, const FString& Reason, bool bWasClean);
	void HandleMessage(TSharedPtr<FMcpBridgeWebSocket> Socket, const FString& Message);
	void HandleCancelRequest(TSharedPtr<FMcpBridgeWebSocket> Socket, const FString& RequestId);
	void HandleHeartbeat(TSharedPtr<FMcpBridgeWebSocket> Socket);

	bool UpdateRateLimit(FMcpBridgeWebSocket* SocketPtr, bool bIncrementMessage, bool bIncrementAutomation, FString& OutReason);

	// Resolve the socket's capability principal from the presented bridge_hello
	// token and bind it in SocketPrincipals. Returns false when the connection
	// must be refused, which is the ONLY authentication verdict for bridge_hello.
	bool AuthenticateSocketPrincipal(FMcpBridgeWebSocket* SocketPtr, const FString& PresentedToken, bool bLegacyTokenMatch);

	// Build and send the bridge_ack, including the additive, secret-free authority
	// descriptor for the principal just bound to this socket.
	void SendBridgeAck(TSharedPtr<FMcpBridgeWebSocket> Socket, FMcpBridgeWebSocket* SocketPtr);

	// Drop the socket's principal and the log subscription it was granted under: a socket that authenticates again
	// (another token, perhaps) subscribes again. Takes AuthSocketsMutex, then LogSubscribersMutex, each alone, so every
	// teardown site keeps its AuthenticatedSockets scope to a single guarded statement.
	void ForgetSocketPrincipal(FMcpBridgeWebSocket* SocketPtr);
	// Drops one socket's auth, principal, log subscription, rate limit and pending routes, then the socket itself.
	void ForgetSocket(const TSharedPtr<FMcpBridgeWebSocket>& Socket);
	// Closes every socket and drops all per-socket state.
	void ForgetAllSockets();

	// Pre-queue security gate for one automation_request. Returns false when the
	// request was refused and a typed automation_response has already been sent,
	// so the caller must not map or dispatch it.
	bool AuthorizeAutomationRequest(TSharedPtr<FMcpBridgeWebSocket> Socket, const TSharedPtr<FJsonObject>& RootObj);

	// Copy of the socket's bound principal, or an unauthenticated principal when
	// none is bound. Taken by value under AuthSocketsMutex so callers never hold
	// a pointer into the map across a teardown.
	FMcpCapabilityPrincipal GetSocketPrincipal(FMcpBridgeWebSocket* SocketPtr);
	// True, with a copy of it, only for an authenticated socket with a principal on record: what a stream sent to
	// sockets reads, so a socket with none is never taken for one held to no path.
	bool FindLiveSocketPrincipal(FMcpBridgeWebSocket* SocketPtr, FMcpCapabilityPrincipal& OutPrincipal);

private:
	TArray<TSharedPtr<FMcpBridgeWebSocket>> ActiveSockets;
	TMap<FString, TSharedPtr<FMcpBridgeWebSocket>> PendingRequestsToSockets;
	TSet<FMcpBridgeWebSocket*> AuthenticatedSockets;
	// Bound at bridge_hello, cleared on teardown, guarded by AuthSocketsMutex. The
	// plugin is the sole authority: the socket's principal is re-consulted before
	// every request is enqueued; the presented token is never stored here.
	TMap<FMcpBridgeWebSocket*, FMcpCapabilityPrincipal> SocketPrincipals;
	TSet<FMcpBridgeWebSocket*> LogSubscriberSockets;
	FTSTicker::FDelegateHandle TickerHandle;
	void HandleContentPathChanged(const FString& RootPath, const FString& ContentPath);
	FDelegateHandle ContentPathMountedHandle;
	FDelegateHandle ContentPathDismountedHandle;
	std::atomic<bool> bContentRootsDirty{false};
	// The change journal number last sent as changes_moved, and when (Tick, game thread).
	uint64 LastChangesSeq = 0;
	double LastChangesPushTime = 0.0;
	// Each client held to paths hears of its own changes alone (McpChangeJournal::MovesFor), on its own clock: where
	// its journal stood when last told, and when. Guarded by AuthSocketsMutex.
	struct FHeldChangesHeard
	{
		int64 Moves = 0;
		double Time = 0.0;
	};
	TMap<FMcpBridgeWebSocket*, FHeldChangesHeard> HeldChangesHeard;
	FMcpMessageReceivedCallback OnMessageReceived;
	FMcpRequestCancelledCallback OnAutomationRequestCancelled;

	// Configuration
	FString EnvListenHost;
	FString EnvListenPorts;
	FString CapabilityToken;
	FString ActiveSessionId;
	FString TlsCertificatePath;
	FString TlsPrivateKeyPath;

	float AutoReconnectDelaySeconds = 5.0f;
	float HeartbeatTimeoutSeconds = 0.0f;

	// Mirror of Settings->bRequireCapabilityToken, assigned from settings at
	// Initialize(). Default true so any path that
	// reads this before Initialize() fails closed (requires a token) rather than
	// silently allowing unauthenticated access.
	bool bRequireCapabilityToken = true;
	bool bEnableTls = false;

	// State
	bool bBridgeAvailable = false;
	bool bReconnectEnabled = true;
	float TimeUntilReconnect = 0.0f;
	double ListenFailingSince = 0.0; // FPlatformTime::Seconds() of the first listener that did not open since one did; 0: none
	// When each authenticated socket last answered a ping. Per socket: one manager-wide stamp let any connection
	// (an unauthenticated one included) arm a timeout that then closed every other connection, again on every tick.
	TMap<FMcpBridgeWebSocket*, double> LastHeartbeatBySocket;
	int32 MaxMessagesPerMinute = 0;
	int32 MaxAutomationRequestsPerMinute = 0;

	struct FSocketRateState
	{
		double WindowStartSeconds = 0.0;
		int32 MessageCount = 0;
		int32 AutomationRequestCount = 0;
	};

	/** In-flight request id -> lower-cased action, for the response log line. */
	TMap<FString, FString> ActiveRequestActions;
	TMap<FMcpBridgeWebSocket*, FSocketRateState> SocketRateLimits;

  mutable FCriticalSection PendingRequestsMutex;
  mutable FCriticalSection RateLimitMutex;
  mutable FCriticalSection LogSubscribersMutex;

  // Guards every runtime AuthenticatedSockets access. AuthSocketsMutex is taken
  // alone and released before PendingRequestsMutex, RateLimitMutex,
  // LogSubscribersMutex, Socket->Close(), or delegate callbacks.
  mutable FCriticalSection AuthSocketsMutex;
};
