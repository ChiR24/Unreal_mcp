#include "Transport/Connection/McpConnectionManagerPrivate.h"

#include "Foundation/Diagnostics/McpDiagnosticsSnapshot.h"

void FMcpConnectionManager::HandleConnected(
    TSharedPtr<FMcpBridgeWebSocket> Socket) {
  if (!Socket.IsValid())
    return;
  const int32 Port = Socket->GetPort();
  if (Socket->IsListening()) {
    ListenFailingSince = 0.0;
    UE_LOG(LogEngineWireSubsystem, Log,
           TEXT("Automation bridge listening on port=%d"), Port);
  } else if (Socket->IsConnected()) {
    UE_LOG(LogEngineWireSubsystem, Log,
           TEXT("Automation bridge connected (socket port=%d)."), Port);
  }
  bBridgeAvailable = true;
}

void FMcpConnectionManager::HandleClientConnected(
    TSharedPtr<FMcpBridgeWebSocket> ClientSocket) {
  if (!ClientSocket.IsValid())
    return;
  {
    FScopeLock Lock(&AuthSocketsMutex);
    AuthenticatedSockets.Remove(ClientSocket.Get());
  }
  ForgetSocketPrincipal(ClientSocket.Get());
  UE_LOG(LogEngineWireSubsystem, Log,
         TEXT("Client socket connected (port=%d)"), ClientSocket->GetPort());

  // AddSP pins this manager per call; the error event carries no socket, so it rides as a weak payload.
  ClientSocket->MessageDelegate.AddSP(this, &FMcpConnectionManager::HandleMessage);
  ClientSocket->ClosedDelegate.AddSP(this, &FMcpConnectionManager::HandleClosed);
  ClientSocket->HeartbeatDelegate.AddSP(this, &FMcpConnectionManager::HandleHeartbeat);
  ClientSocket->ConnectionErrorDelegate.AddSP(this, &FMcpConnectionManager::HandleConnectionError,
                                              TWeakPtr<FMcpBridgeWebSocket>(ClientSocket));

  if (!ActiveSockets.Contains(ClientSocket)) {
    ActiveSockets.Add(ClientSocket);
  }
  bBridgeAvailable = true;
  ClientSocket->NotifyMessageHandlerRegistered();
}

void FMcpConnectionManager::HandleConnectionError(
    const FString &Error, TWeakPtr<FMcpBridgeWebSocket> WeakSocket) {
  const TSharedPtr<FMcpBridgeWebSocket> Socket = WeakSocket.Pin();
  const int32 Port = Socket.IsValid() ? Socket->GetPort() : -1;
  UE_LOG(LogEngineWireSubsystem, Warning,
         TEXT("Automation bridge socket error (port=%d): %s"), Port, *Error);
  // An error close is a disconnect summary, kept in memory here; the disk
  // write is queued as its own game-thread task.
  FMcpDiagnosticsSnapshot::Get().RecordDisconnect(TEXT("error"));
  FMcpDiagnosticsSnapshot::PersistCurrentAsync();

  if (Socket.IsValid()) {
    Socket->MessageDelegate.RemoveAll(this);
    Socket->ClosedDelegate.RemoveAll(this);
    Socket->ConnectionErrorDelegate.RemoveAll(this);
    Socket->HeartbeatDelegate.RemoveAll(this);
    Socket->Close();
    ForgetSocket(Socket);
  }

  if (ActiveSockets.Num() == 0) {
    if (bReconnectEnabled) {
      TimeUntilReconnect = AutoReconnectDelaySeconds;
    }
  }
}

// A listener that did not open goes at once: each try makes new ones, and beside an editor that had their ports the dead
// ones piled up. A port is asked for again for half a minute, as the native server's is (RetryNative): taken over later, it
// would bring another project's clients here.
void FMcpConnectionManager::HandleServerConnectionError(
    const FString &Error, TWeakPtr<FMcpBridgeWebSocket> WeakSocket) {
  const TSharedPtr<FMcpBridgeWebSocket> Socket = WeakSocket.Pin();
  const int32 Port = Socket.IsValid() ? Socket->GetPort() : -1;
  if (Socket.IsValid()) {
    ForgetSocket(Socket);
  }
  const double Now = FPlatformTime::Seconds();
  ListenFailingSince = ListenFailingSince > 0.0 ? ListenFailingSince : Now;
  if (bReconnectEnabled && Now - ListenFailingSince < 30.0) {
    UE_LOG(LogEngineWireSubsystem, Warning,
           TEXT("Automation bridge server error (port=%d): %s"), Port, *Error);
    TimeUntilReconnect = AutoReconnectDelaySeconds;
    return;
  }
  UE_LOG(LogEngineWireSubsystem, Error,
         TEXT("Automation bridge server error (port=%d): %s. Not tried again until this editor is started again."), Port, *Error);
}

void FMcpConnectionManager::HandleClosed(TSharedPtr<FMcpBridgeWebSocket> Socket,
                                         int32 StatusCode,
                                         const FString &Reason,
                                         bool bWasClean) {
  const int32 Port = Socket.IsValid() ? Socket->GetPort() : -1;
  UE_LOG(LogEngineWireSubsystem, Log,
         TEXT("Socket closed: port=%d code=%d reason=%s clean=%s"), Port,
         StatusCode, *Reason, bWasClean ? TEXT("true") : TEXT("false"));
  // 4004 (HANDSHAKE_REQUIRED) and 4005 (INVALID_CAPABILITY_TOKEN) are
  // both handshake failures; a 4005-only record left lastHandshake unset for
  // a 4004-only interaction. The close-code mapping is bounded by the store's
  // allowlist {closed, error}: 1000/1001 -> closed, everything else -> error.
  if (StatusCode == McpWsClose::HandshakeRequired || StatusCode == McpWsClose::InvalidCapabilityToken) {
    FMcpDiagnosticsSnapshot::Get().RecordHandshake(false);
  }
  // A disconnect summary is kept in memory here; the disk write is queued
  // as its own game-thread task.
  FMcpDiagnosticsSnapshot::Get().RecordDisconnect((StatusCode == McpWsClose::Normal || StatusCode == McpWsClose::GoingAway) ? TEXT("closed") : TEXT("error"));
  FMcpDiagnosticsSnapshot::PersistCurrentAsync();
  if (Socket.IsValid()) {
    ForgetSocket(Socket);
  }
  if (ActiveSockets.Num() == 0 && bReconnectEnabled) {
    TimeUntilReconnect = AutoReconnectDelaySeconds;
  }
}

void FMcpConnectionManager::HandleHeartbeat(
    TSharedPtr<FMcpBridgeWebSocket> Socket) {
  // Only a socket past bridge_hello is tracked, and only it is closed when its own pings stop (Tick).
  FScopeLock Lock(&AuthSocketsMutex);
  if (Socket.IsValid() && AuthenticatedSockets.Contains(Socket.Get())) {
    LastHeartbeatBySocket.Add(Socket.Get(), FPlatformTime::Seconds());
  }
}

void FMcpConnectionManager::ForgetSocket(const TSharedPtr<FMcpBridgeWebSocket> &Socket) {
  {
    FScopeLock Lock(&AuthSocketsMutex);
    AuthenticatedSockets.Remove(Socket.Get());
    LastHeartbeatBySocket.Remove(Socket.Get());
  }
  ForgetSocketPrincipal(Socket.Get());
  {
    FScopeLock Lock(&RateLimitMutex);
    SocketRateLimits.Remove(Socket.Get());
  }
  {
    FScopeLock Lock(&PendingRequestsMutex);
    for (auto It = PendingRequestsToSockets.CreateIterator(); It; ++It) {
      if (It->Value.Get() == Socket.Get()) {
        It.RemoveCurrent();
      }
    }
  }
  ActiveSockets.Remove(Socket);
}

void FMcpConnectionManager::ForgetAllSockets() {
  for (TSharedPtr<FMcpBridgeWebSocket> &Socket : ActiveSockets) {
    if (Socket.IsValid()) {
      Socket->Close();
    }
  }
  ActiveSockets.Empty();
  {
    FScopeLock Lock(&AuthSocketsMutex);
    AuthenticatedSockets.Empty();
    LastHeartbeatBySocket.Empty();
    // Principals are security state keyed by a raw socket pointer; they must not
    // outlive the sockets just released.
    SocketPrincipals.Empty();
  }
  {
    FScopeLock Lock(&LogSubscribersMutex);
    LogSubscriberSockets.Empty();
  }
  {
    FScopeLock Lock(&RateLimitMutex);
    SocketRateLimits.Empty();
  }
  {
    FScopeLock Lock(&PendingRequestsMutex);
    PendingRequestsToSockets.Empty();
  }
}
