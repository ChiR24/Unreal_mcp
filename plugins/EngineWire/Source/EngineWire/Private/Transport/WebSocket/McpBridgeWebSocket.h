#pragma once

#include "CoreMinimal.h"
#include "HAL/Runnable.h"

#include <atomic>

class FSocket;
class FInternetAddr;
class FRunnableThread;
class FEvent;

#if WITH_SSL
struct ssl_ctx_st;
typedef struct ssl_ctx_st SSL_CTX;
struct ssl_st;
typedef struct ssl_st SSL;
#endif

// The close codes this bridge sends and reads. 1000-1009 are RFC 6455's; 4000 and up are the bridge's own.
namespace McpWsClose
{
inline constexpr int32 Normal = 1000;
inline constexpr int32 GoingAway = 1001;
inline constexpr int32 ProtocolError = 1002;          // a client frame that is not masked
inline constexpr int32 MessageTooBig = 1009;
inline constexpr int32 ConnectionFailed = 4000;       // the TLS or HTTP upgrade failed, or the heartbeat stopped
inline constexpr int32 ReadFailed = 4001;
inline constexpr int32 FramingViolation = 4002;       // a fragmented control frame, a stray or interleaved data frame
inline constexpr int32 UnsupportedData = 4003;        // a binary frame or an unknown opcode
inline constexpr int32 HandshakeRequired = 4004;      // a request before bridge_hello
inline constexpr int32 InvalidCapabilityToken = 4005;
inline constexpr int32 RateLimited = 4008;
inline constexpr int32 Refused = 4403;                // a browser Origin, or no matching subprotocol
}
class FMcpBridgeWebSocket;

DECLARE_MULTICAST_DELEGATE_OneParam(FMcpBridgeWebSocketConnectedEvent, TSharedPtr<FMcpBridgeWebSocket>);
DECLARE_MULTICAST_DELEGATE_OneParam(FMcpBridgeWebSocketConnectionErrorEvent, const FString& /*Error*/);
DECLARE_MULTICAST_DELEGATE_FourParams(FMcpBridgeWebSocketClosedEvent, TSharedPtr<FMcpBridgeWebSocket>, int32, const FString&, bool);
DECLARE_MULTICAST_DELEGATE_TwoParams(FMcpBridgeWebSocketMessageEvent, TSharedPtr<FMcpBridgeWebSocket>, const FString& /*Message*/);
DECLARE_MULTICAST_DELEGATE_OneParam(FMcpBridgeWebSocketHeartbeatEvent, TSharedPtr<FMcpBridgeWebSocket>);
DECLARE_MULTICAST_DELEGATE_OneParam(FMcpBridgeWebSocketClientConnectedEvent, TSharedPtr<FMcpBridgeWebSocket>);

/**
 * Minimal WebSocket server used by the EngineWire subsystem.
 * Supports text frames over ws:// and optional wss:// transports for local automation traffic.
 */
class FMcpBridgeWebSocket final : public TSharedFromThis<FMcpBridgeWebSocket>, public FRunnable
{
public:
    FMcpBridgeWebSocket(int32 InPort, const FString& InHost = FString(), int32 InListenBacklog = 10, float InAcceptSleepSeconds = 0.01f, bool bInEnableTls = false, const FString& InTlsCertificatePath = FString(), const FString& InTlsPrivateKeyPath = FString());
    FMcpBridgeWebSocket(FSocket* InClientSocket, bool bInEnableTls = false, const FString& InTlsCertificatePath = FString(), const FString& InTlsPrivateKeyPath = FString());
    virtual ~FMcpBridgeWebSocket() override;

    void Connect();
    void Listen();
    void Close(int32 StatusCode = McpWsClose::Normal, const FString& Reason = FString());
    bool Send(const FString& Data);
    bool Send(const void* Data, SIZE_T Length);
    bool IsConnected() const;
    bool IsListening() const;
    // Whether the worker thread has entered its loop: Close wakes a running worker rather than freeing its socket.
    bool IsWorkerRunning() const;

    int32 GetPort() const { return Port; }

    // Whether the listener this connection came in on is bound to loopback only: read from its real bind, not from
    // bAllowNonLoopback, which can change while a LAN listener stays up. False (fail closed) when unknown.
    bool IsListenerLoopback() const { return bListenerLoopback; }

    // Delegates
    FMcpBridgeWebSocketConnectedEvent ConnectedDelegate;
    FMcpBridgeWebSocketConnectionErrorEvent ConnectionErrorDelegate;
    FMcpBridgeWebSocketClosedEvent ClosedDelegate;
    FMcpBridgeWebSocketMessageEvent MessageDelegate;
    FMcpBridgeWebSocketHeartbeatEvent HeartbeatDelegate;
    FMcpBridgeWebSocketClientConnectedEvent ClientConnectedDelegate;

    // Notify the socket implementation that the message handler has been
    // registered on the game thread. This is used to avoid a race where the
    // client may send the initial application-level handshake immediately
    // after the WebSocket upgrade completes and before game-thread handlers
    // are attached. The server thread will wait briefly for this signal
    // before it begins draining frames.
    void NotifyMessageHandlerRegistered();

    // FRunnable
    virtual bool Init() override;
    virtual uint32 Run() override;
    virtual void Stop() override;

private:
    uint32 RunClient();
    uint32 RunServer();
    void HandleAcceptedClient(FSocket* ClientSocket);
    void TearDown(const FString& Reason, bool bWasClean, int32 StatusCode);
    bool PerformServerHandshake();
    // Writes Frame whole, each write waiting at most Seconds for the socket to take it (0: only what it takes now).
    bool SendFrame(const TArray<uint8>& Frame, double Seconds = 2.0);
    bool SendTextFrame(const void* Data, SIZE_T Length);
    // bOnlyIfFree: sent only when no other write holds the connection, and only what the socket takes at once.
    bool SendControlFrame(uint8 ControlOpCode, const TArray<uint8>& Payload, bool bOnlyIfFree = false);
    void SendCloseFrame(int32 StatusCode, const FString& Reason, bool bOnlyIfFree = false);
    void HandleTextPayload(const TArray<uint8>& Payload);
    void ResetFragmentState();
    bool ReceiveFrame();
    bool ReceiveExact(uint8* Buffer, SIZE_T Length);
    bool SendRaw(const uint8* Data, int32 Length, int32& OutBytesSent);
    bool RecvRaw(uint8* Data, int32 Length, int32& OutBytesRead);
    int32 WaitToSend(double Seconds);
    int32 WaitNativeSocket(bool bForWrite, double Seconds) const;
    bool InitializeTlsContext();
    bool EstablishTls();
    void ShutdownTls();
    void CloseNativeSocket();
    void InterruptNativeSocket();
    FSocket* DetachSocket();
    void CloseListenSocket();
    void DestroyListenSocket();

    FSocket* Socket = nullptr;
    int32 Port = 0;
    FString Protocols = TEXT("mcp-automation");
    FString ListenHost;

    // SendMutex: frames are written whole, from the game thread and the worker. ReceiveMutex: PendingReceived.
    FCriticalSection SendMutex;
    // Every call on SslHandle: OpenSSL lets one thread at a time use an SSL object, and the worker reads while the game
    // thread (replies, log lines) and the worker (pongs, its close frame) write. Taken inside SendMutex, never held
    // while waiting on the socket: TLS runs on a non-blocking socket (EstablishTls).
    FCriticalSection SslMutex;
    FCriticalSection ReceiveMutex;
    TArray<uint8> PendingReceived;
    TArray<uint8> FragmentAccumulator;
    bool bFragmentMessageActive = false;


    // Server mode members
    bool bServerMode = false;
    FSocket* ListenSocket = nullptr;
    FRunnableThread* Thread = nullptr;
    FEvent* StopEvent = nullptr;
    FCriticalSection ListenSocketMutex;
    FCriticalSection ClientSocketsMutex;
    TArray<TSharedPtr<FMcpBridgeWebSocket>> ClientSockets;

    // Server tuning
    int32 ListenBacklog = 10;
    float AcceptSleepSeconds = 0.01f;

    // Connection state
    bool bConnected = false;
    bool bListening = false;
    bool bListenerLoopback = false;
    bool bStopping = false;
    TAtomic<bool> bCloseStarted{false};
    TAtomic<bool> bCloseFrameSent{false};
    // Set by the first failed send: the connection is ending, and nothing more is sent to it.
    TAtomic<bool> bSendFailed{false};
    // Run() is executing: the worker owns Socket and the TLS state until it returns.
    TAtomic<bool> bWorkerRunning{false};
    // Set under SendMutex when Connect starts the worker, which from then on frees Socket (TearDown): Close decides under
    // the same lock whether to wake the worker or free the socket itself, so a worker that has not reached Run yet never
    // meets a socket Close freed.
    bool bWorkerOwnsSocket = false;
    // What the last TLS write that could not finish waits for (the socket readable, else writable). Under SendMutex.
    bool bTlsSendWantsRead = false;
    // TearDown has run: a connection ends once, and its owners hear of it once.
    TAtomic<bool> bTornDown{false};
    // The handle the worker gives the game thread with each event. Taken in Connect and Listen, while an owner holds
    // this object: the worker can still be running inside the destructor (which waits for it), where AsWeak() fails.
    TWeakPtr<FMcpBridgeWebSocket> WorkerSelf;

    bool bUseTls = false;
#if WITH_SSL
    SSL_CTX* SslContext = nullptr;
    SSL* SslHandle = nullptr;
#else
    void* SslContext = nullptr;
    void* SslHandle = nullptr;
#endif
    // The OS socket OpenSSL uses, once EstablishTls takes it over. Atomic: Close interrupts it without a lock, so a write
    // stuck on a peer that stopped reading ends at once rather than when its wait runs out.
    std::atomic<UPTRINT> NativeSocketHandle{0};
    // Set once InterruptNativeSocket has shut the OS socket down: WSAPoll is not woken by that, so a wait on Windows
    // reads this between its short slices (WaitNativeSocket).
    std::atomic<bool> bNativeInterrupted{false};
    bool bNativeSocketReleased = false;
    FString TlsCertificatePath;
    FString TlsPrivateKeyPath;

    // Synchronization event used to coordinate between the server socket
    // worker thread and the game thread. When a server-accepted connection
    // completes the HTTP/WebSocket upgrade the worker thread will wait for
    // the game thread to attach message handlers (OnMessage) so that the
    // initial application-level handshake (bridge_hello) is not lost.
    FEvent* HandlerReadyEvent = nullptr;
    // Set to true by the game thread when it has registered the message
    // handler for this client connection.
    TAtomic<bool> bHandlerRegistered{false};
};
