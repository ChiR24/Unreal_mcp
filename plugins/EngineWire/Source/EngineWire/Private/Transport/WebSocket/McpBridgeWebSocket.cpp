#include "Transport/WebSocket/McpBridgeWebSocket.h"

#include "EngineWireSubsystem.h"
#include "Transport/WebSocket/McpBridgeWebSocketPrivate.h"

#include "Containers/StringConv.h"
#include "HAL/Event.h"
#include "HAL/PlatformAtomics.h"
#include "HAL/PlatformProcess.h"
#include "HAL/RunnableThread.h"
#include "Misc/ByteSwap.h"
#include "Misc/ScopeLock.h"
#include "SocketSubsystem.h"
#include "Sockets.h"

FMcpBridgeWebSocket::FMcpBridgeWebSocket(int32 InPort, const FString &InHost,
                                         int32 InListenBacklog,
                                         float InAcceptSleepSeconds,
                                         bool bInEnableTls,
                                         const FString &InTlsCertificatePath,
                                         const FString &InTlsPrivateKeyPath)
    : Port(InPort), ListenHost(InHost), bServerMode(true),
      ListenBacklog(InListenBacklog), AcceptSleepSeconds(InAcceptSleepSeconds),
      bUseTls(bInEnableTls), TlsCertificatePath(InTlsCertificatePath),
      TlsPrivateKeyPath(InTlsPrivateKeyPath) {}

FMcpBridgeWebSocket::FMcpBridgeWebSocket(FSocket *InClientSocket,
                                         bool bInEnableTls,
                                         const FString &InTlsCertificatePath,
                                         const FString &InTlsPrivateKeyPath)
    : Socket(InClientSocket), bConnected(true),
      bUseTls(bInEnableTls), TlsCertificatePath(InTlsCertificatePath),
      TlsPrivateKeyPath(InTlsPrivateKeyPath) {}

FMcpBridgeWebSocket::~FMcpBridgeWebSocket() {
  Close();

  if (Thread) {
    Thread->Kill(true);
    delete Thread;
    Thread = nullptr;
  }

  ShutdownTls();
  if (HandlerReadyEvent) {
    FPlatformProcess::ReturnSynchEventToPool(HandlerReadyEvent);
    HandlerReadyEvent = nullptr;
  }

  if (StopEvent) {
    FPlatformProcess::ReturnSynchEventToPool(StopEvent);
    StopEvent = nullptr;
  }

  if (FSocket *LocalSocket = DetachSocket()) {
    LocalSocket->Close();
    ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->DestroySocket(LocalSocket);
  }
  CloseNativeSocket();
}

FSocket *FMcpBridgeWebSocket::DetachSocket() {
  return static_cast<FSocket *>(FPlatformAtomics::InterlockedExchangePtr(
      reinterpret_cast<void **>(&Socket), nullptr));
}

void FMcpBridgeWebSocket::CloseListenSocket() {
  FScopeLock Lock(&ListenSocketMutex);
  if (ListenSocket) {
    ListenSocket->Close();
  }
}

void FMcpBridgeWebSocket::DestroyListenSocket() {
  FSocket *SocketToDestroy = nullptr;
  {
    FScopeLock Lock(&ListenSocketMutex);
    SocketToDestroy = ListenSocket;
    ListenSocket = nullptr;
  }

  if (SocketToDestroy) {
    SocketToDestroy->Close();
    ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)
        ->DestroySocket(SocketToDestroy);
  }
}

void FMcpBridgeWebSocket::NotifyMessageHandlerRegistered() {
  bHandlerRegistered = true;
  if (HandlerReadyEvent) {
    HandlerReadyEvent->Trigger();
  }
}

void FMcpBridgeWebSocket::Connect() {
  if (Thread) {
    return;
  }

  {
    // A server's Close can reach an accepted connection on the game thread while its listener's worker connects it: a
    // Close begun before this check starts nothing, and from here on Close wakes the worker rather than freeing the
    // socket. bStopping is not cleared here (a connection starts with it clear and never connects again once closed),
    // so a Close that begins between this check and the thread's start leaves it set for the worker to find.
    FScopeLock Guard(&SendMutex);
    if (bCloseStarted) {
      return;
    }
    bWorkerOwnsSocket = true;
  }
  // No StopEvent: a connection's worker waits on its socket, which Close wakes (InterruptNativeSocket, Shutdown).
  WorkerSelf = AsWeak();
  Thread = FRunnableThread::Create(this, TEXT("FMcpBridgeWebSocketWorker"), 0,
                                   TPri_Normal);
  if (!Thread) {
    {
      FScopeLock Guard(&SendMutex);
      bWorkerOwnsSocket = false;
    }
    McpBridgeWebSocket::DispatchOnGameThread([WeakThis = WorkerSelf] {
      if (TSharedPtr<FMcpBridgeWebSocket> Pinned = WeakThis.Pin()) {
        Pinned->ConnectionErrorDelegate.Broadcast(
            TEXT("Failed to create WebSocket worker thread."));
      }
    });
  }
}

void FMcpBridgeWebSocket::Listen() {
  if (Thread || !bServerMode) {
    return;
  }

  bStopping = false;
  WorkerSelf = AsWeak();
  StopEvent = FPlatformProcess::GetSynchEventFromPool(true);
  UE_LOG(LogEngineWireSubsystem, Log,
         TEXT("Spawning MCP automation server thread for %s:%d"), *ListenHost,
         Port);
  Thread = FRunnableThread::Create(
      this, TEXT("FMcpBridgeWebSocketServerWorker"), 0, TPri_Normal);
  if (!Thread) {
    UE_LOG(LogEngineWireSubsystem, Error,
           TEXT("Failed to create server thread for MCP automation bridge."));
    McpBridgeWebSocket::DispatchOnGameThread([WeakThis = WorkerSelf] {
      if (TSharedPtr<FMcpBridgeWebSocket> Pinned = WeakThis.Pin()) {
        Pinned->ConnectionErrorDelegate.Broadcast(
            TEXT("Failed to create WebSocket server worker thread."));
      }
    });
  }
}

void FMcpBridgeWebSocket::Close(int32 StatusCode, const FString &Reason) {
  if (bCloseStarted.Exchange(true)) {
    return;
  }

  bStopping = true;
  if (StopEvent) {
    StopEvent->Trigger();
  }

  CloseListenSocket();

  TArray<TSharedPtr<FMcpBridgeWebSocket>> SocketsToClose;
  {
    FScopeLock Lock(&ClientSocketsMutex);
    SocketsToClose = MoveTemp(ClientSockets);
  }

  for (TSharedPtr<FMcpBridgeWebSocket> &ClientSock : SocketsToClose) {
    if (ClientSock.IsValid()) {
      ClientSock->Close(StatusCode, Reason);
    }
  }

  // The close frame goes only if no other write holds the connection and the socket takes it at once: a write waiting
  // on a peer that stopped reading holds SendMutex for up to 2 s, and the interrupt below ends that wait.
  SendCloseFrame(StatusCode, Reason, true);

  // A started worker may be inside Recv or SSL_read on this socket right now, or about to be: freeing it from this
  // thread (the game thread, on a refused request) freed it under that call. Wake the worker instead; its TearDown frees
  // it there. A plain socket's worker waiting for the upgrade request blocks in Recv, so its socket is shut down to wake
  // it. The TLS socket is woken first, without a lock: a write waiting on a peer that stopped reading holds SendMutex
  // (at most 2 s) and ends at once. TLS takes the OS socket over from the FSocket under SendMutex (EstablishTls), so
  // under it one of them is there; Connect marks the worker's under it too.
  InterruptNativeSocket();
  {
    FScopeLock Guard(&SendMutex);
    if (bWorkerOwnsSocket && !(Thread && FPlatformTLS::GetCurrentThreadId() == Thread->GetThreadID())) {
      InterruptNativeSocket();
      if (Socket) {
        Socket->Shutdown(ESocketShutdownMode::ReadWrite);
      }
      return;
    }
  }

  if (FSocket *LocalSocket = DetachSocket()) {
    LocalSocket->Close();
    ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->DestroySocket(LocalSocket);
  }

  ShutdownTls();
  CloseNativeSocket();
}

bool FMcpBridgeWebSocket::Send(const FString &Data) {
  FTCHARToUTF8 Converter(*Data);
  return Send(Converter.Get(), Converter.Length());
}

bool FMcpBridgeWebSocket::Send(const void *Data, SIZE_T Length) {
  if (!IsConnected()) {
    return false;
  }
  if (bUseTls) {
    if (!SslHandle) {
      return false;
    }
  } else if (!Socket) {
    return false;
  }

  return SendTextFrame(Data, Length);
}

bool FMcpBridgeWebSocket::IsConnected() const { return bConnected; }

bool FMcpBridgeWebSocket::IsListening() const { return bListening; }

bool FMcpBridgeWebSocket::IsWorkerRunning() const { return bWorkerRunning; }

bool FMcpBridgeWebSocket::Init() { return true; }

uint32 FMcpBridgeWebSocket::Run() {
  bWorkerRunning = true;
  const uint32 Result = bServerMode ? RunServer() : RunClient();
  bWorkerRunning = false;
  return Result;
}

void FMcpBridgeWebSocket::Stop() {
  bStopping = true;
  if (StopEvent) {
    StopEvent->Trigger();
  }
}

void FMcpBridgeWebSocket::TearDown(const FString &Reason, bool bWasClean,
                                   int32 StatusCode) {
  // The read that fails tears the connection down, and RunClient's end does again for a loop that stopped without
  // one: the second would tell the owners of a close twice, the second time as an error.
  if (bTornDown.Exchange(true)) {
    return;
  }
  SendCloseFrame(StatusCode, Reason);
  {
    // Send runs on the game thread under SendMutex, so the socket goes under it too. The TLS state and its OS socket
    // wait for the destructor, which runs once every holder drops this connection; the OS socket is shut down here, so
    // the peer sees the connection end while one still holds it.
    FScopeLock Guard(&SendMutex);
    if (FSocket *LocalSocket = DetachSocket()) {
      LocalSocket->Close();
      ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->DestroySocket(LocalSocket);
    }
    InterruptNativeSocket();
  }

  const bool bWasConnected = bConnected;
  bConnected = false;
  ResetFragmentState();

  McpBridgeWebSocket::DispatchOnGameThread([WeakThis = WorkerSelf, Reason, bWasClean, StatusCode,
                        bWasConnected] {
    if (TSharedPtr<FMcpBridgeWebSocket> Pinned = WeakThis.Pin()) {
      if (!bWasConnected) {
        Pinned->ConnectionErrorDelegate.Broadcast(Reason);
      }
      Pinned->ClosedDelegate.Broadcast(Pinned, StatusCode, Reason, bWasClean);
    }
  });
}
