#include "Transport/WebSocket/McpBridgeWebSocket.h"

#include "EngineWireSubsystem.h"
#include "Misc/EngineVersion.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "SocketSubsystem.h"
#include "Sockets.h"
#include "Transport/WebSocket/McpBridgeWebSocketOpenSsl.h"

#if WITH_SSL

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <winsock2.h>
#include "Windows/HideWindowsPlatformTypes.h"
#else
#include <cerrno>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

bool FMcpBridgeWebSocket::InitializeTlsContext() {
  if (SslContext) {
    return true;
  }

  // No call to the engine's SSL manager: it initialises OpenSSL only in a monolithic build and answers false in a
  // modular one, which the editor always is, so asking it refused every connection. This module links its own OpenSSL
  // (1.1.1 on every engine from 5.0), which initialises itself on first use.
  const SSL_METHOD *Method = TLS_server_method();
  if (!Method) {
    UE_LOG(LogEngineWireSubsystem, Error,
           TEXT("Failed to resolve TLS server method."));
    return false;
  }

  SslContext = SSL_CTX_new(Method);
  if (!SslContext) {
    UE_LOG(LogEngineWireSubsystem, Error,
           TEXT("Failed to create SSL server context."));
    return false;
  }

  SSL_CTX_set_min_proto_version(SslContext, TLS1_2_VERSION);
  // No renegotiation: under TLS 1.2 a client could otherwise make a write wait for a read the worker is doing.
  SSL_CTX_set_options(SslContext, SSL_OP_NO_COMPRESSION | SSL_OP_NO_RENEGOTIATION);

  if (TlsCertificatePath.IsEmpty() || TlsPrivateKeyPath.IsEmpty()) {
    UE_LOG(LogEngineWireSubsystem, Error,
           TEXT("TLS is enabled but certificate or key path is missing."));
    return false;
  }

  if (!FPaths::FileExists(TlsCertificatePath)) {
    UE_LOG(LogEngineWireSubsystem, Error,
           TEXT("TLS certificate not found: %s"), *TlsCertificatePath);
    return false;
  }

  if (!FPaths::FileExists(TlsPrivateKeyPath)) {
    UE_LOG(LogEngineWireSubsystem, Error,
           TEXT("TLS private key not found: %s"), *TlsPrivateKeyPath);
    return false;
  }

  const FTCHARToUTF8 CertPathUtf8(*TlsCertificatePath);
  const FTCHARToUTF8 KeyPathUtf8(*TlsPrivateKeyPath);
  if (SSL_CTX_use_certificate_file(SslContext, CertPathUtf8.Get(),
                                   SSL_FILETYPE_PEM) <= 0) {
    UE_LOG(LogEngineWireSubsystem, Error,
           TEXT("Failed to load TLS certificate: %s"), *TlsCertificatePath);
    return false;
  }
  if (SSL_CTX_use_PrivateKey_file(SslContext, KeyPathUtf8.Get(),
                                  SSL_FILETYPE_PEM) <= 0) {
    UE_LOG(LogEngineWireSubsystem, Error,
           TEXT("Failed to load TLS private key: %s"), *TlsPrivateKeyPath);
    return false;
  }
  if (SSL_CTX_check_private_key(SslContext) != 1) {
    UE_LOG(LogEngineWireSubsystem, Error,
           TEXT("TLS private key does not match certificate."));
    return false;
  }

  SSL_CTX_set_verify(SslContext, SSL_VERIFY_NONE, nullptr);
  return true;
}

bool FMcpBridgeWebSocket::EstablishTls() {
  if (!bUseTls) {
    return true;
  }

// TLS takes the OS socket over from the engine's FSocket, which can hand it out only where it has ReleaseNativeSocket.
#if MCP_HAS_SOCKET_RELEASE_NATIVE
  if (!Socket || bNativeSocketReleased) {
    UE_LOG(LogEngineWireSubsystem, Error,
           TEXT("TLS requested without a valid socket."));
    return false;
  }

  if (!InitializeTlsContext()) {
    return false;
  }

  {
    // Close from another thread shuts the socket down under SendMutex: the hand-over goes under it too, so Close finds
    // the FSocket or the native handle, never an FSocket being freed. Non-blocking from here on: no SSL call holds
    // SslMutex while it waits, and every wait is bounded (a write 2 s, see SendFrame; a read 50 ms at a time).
    FScopeLock Guard(&SendMutex);
    if (!Socket || !Socket->SetNonBlocking(true)) {
      UE_LOG(LogEngineWireSubsystem, Error, TEXT("TLS requested without a valid socket."));
      return false;
    }
    NativeSocketHandle = Socket->ReleaseNativeSocket();
    bNativeSocketReleased = true;
    ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->DestroySocket(Socket);
    Socket = nullptr;
  }

  if (NativeSocketHandle == 0) {
    UE_LOG(LogEngineWireSubsystem, Error,
           TEXT("Failed to obtain native socket handle for TLS."));
    return false;
  }

  // The handshake runs on an SSL object of its own, published once it completes: a close frame sent meanwhile (Close on
  // the game thread) finds no SslHandle and sends nothing, rather than writing into the handshake.
  SSL *Handshake = SSL_new(SslContext);
  if (!Handshake) {
    UE_LOG(LogEngineWireSubsystem, Error,
           TEXT("Failed to create SSL connection state."));
    return false;
  }
  SSL_set_fd(Handshake, static_cast<int>(NativeSocketHandle.load()));
  for (;;) {
    ERR_clear_error();
    const int Result = SSL_accept(Handshake);
    if (Result == 1) {
      break;
    }
    const int Error = SSL_get_error(Handshake, Result);
    if (bStopping || (Error != SSL_ERROR_WANT_READ && Error != SSL_ERROR_WANT_WRITE) ||
        WaitNativeSocket(Error == SSL_ERROR_WANT_WRITE, 0.05) < 0) {
      if (!bStopping) {
        UE_LOG(LogEngineWireSubsystem, Error, TEXT("TLS handshake failed."));
      }
      SSL_free(Handshake);
      return false;
    }
  }
  FScopeLock Guard(&SendMutex);
  FScopeLock SslGuard(&SslMutex);
  SslHandle = Handshake;
  return true;
#else
  UE_LOG(LogEngineWireSubsystem, Error,
         TEXT("TLS requires UE 5.7 or later. Current version: %s. Cannot establish TLS connection."),
         *FEngineVersion::Current().ToString(EVersionComponent::Minor));
  return false;
#endif
}

void FMcpBridgeWebSocket::ShutdownTls() {
  if (SslHandle) {
    SSL_shutdown(SslHandle);
    SSL_free(SslHandle);
    SslHandle = nullptr;
  }

  if (SslContext) {
    SSL_CTX_free(SslContext);
    SslContext = nullptr;
  }
}

void FMcpBridgeWebSocket::CloseNativeSocket() {
  const UPTRINT Handle = NativeSocketHandle.exchange(0);
  if (Handle == 0) {
    return;
  }
#if PLATFORM_WINDOWS
  closesocket(static_cast<SOCKET>(Handle));
#else
  close(static_cast<int>(Handle));
#endif
}

// Wakes a worker or a writer waiting on the native socket without freeing anything they are using: their wait returns,
// and their next SSL call fails. A POSIX poll returns on the shutdown itself; on Windows the wait reads the flag.
void FMcpBridgeWebSocket::InterruptNativeSocket() {
  const UPTRINT Handle = NativeSocketHandle.load();
  if (Handle == 0) {
    return;
  }
#if PLATFORM_WINDOWS
  shutdown(static_cast<SOCKET>(Handle), SD_BOTH);
#else
  shutdown(static_cast<int>(Handle), SHUT_RDWR);
#endif
  bNativeInterrupted = true;
}

// Waits up to Seconds for the native socket to take a write (bForWrite) or to have something to read: 1 when it does (or
// has ended: the next SSL call says how), 0 when the time ran out, -1 when there is no socket or the wait failed.
int32 FMcpBridgeWebSocket::WaitNativeSocket(const bool bForWrite, const double Seconds) const {
  const UPTRINT Handle = NativeSocketHandle.load();
  if (Handle == 0) {
    return -1;
  }
  const int Milliseconds = static_cast<int>(Seconds * 1000.0);
#if PLATFORM_WINDOWS
  WSAPOLLFD Poll = {};
  Poll.fd = static_cast<SOCKET>(Handle);
  Poll.events = bForWrite ? POLLWRNORM : POLLRDNORM;
  // WSAPoll does not return when another thread shuts its socket down, as a POSIX poll does: a write waiting on a peer
  // that stopped reading kept SendMutex for its whole 2 s, and a Close from another thread waited with it. The wait is
  // taken 20 ms at a time and ends once InterruptNativeSocket has run; the next SSL call then fails, as it does there.
  int Result = 0;
  for (int Left = Milliseconds; Result == 0; Left -= 20) {
    if (bNativeInterrupted.load()) {
      Result = 1;
      break;
    }
    Result = WSAPoll(&Poll, 1, FMath::Clamp(Left, 0, 20));
    if (Left <= 20) {
      break;
    }
  }
#else
  pollfd Poll = {};
  Poll.fd = static_cast<int>(Handle);
  Poll.events = bForWrite ? POLLOUT : POLLIN;
  int Result = 0;
  do {
    Result = poll(&Poll, 1, Milliseconds);
  } while (Result < 0 && errno == EINTR);
#endif
  return Result < 0 ? -1 : Result > 0 ? 1 : 0;
}

#else

bool FMcpBridgeWebSocket::InitializeTlsContext() {
  if (bUseTls) {
    UE_LOG(LogEngineWireSubsystem, Warning,
           TEXT("TLS requested but WITH_SSL is not enabled."));
  }
  return !bUseTls;
}

bool FMcpBridgeWebSocket::EstablishTls() {
  if (bUseTls) {
    UE_LOG(LogEngineWireSubsystem, Error,
           TEXT("TLS requested but WITH_SSL is not enabled."));
    return false;
  }
  return true;
}

void FMcpBridgeWebSocket::ShutdownTls() {}

void FMcpBridgeWebSocket::CloseNativeSocket() {}

void FMcpBridgeWebSocket::InterruptNativeSocket() {}

int32 FMcpBridgeWebSocket::WaitNativeSocket(const bool, const double) const { return -1; }

#endif
