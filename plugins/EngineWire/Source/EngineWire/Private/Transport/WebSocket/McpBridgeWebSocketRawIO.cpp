#include "Transport/WebSocket/McpBridgeWebSocket.h"

#include "Misc/ScopeLock.h"
#include "Sockets.h"
#include "Transport/WebSocket/McpBridgeWebSocketOpenSsl.h"

// Under SendMutex. TLS writes on a non-blocking socket (EstablishTls): a write the socket cannot take now sends nothing
// (OutBytesSent 0) and notes what it waits for; SendFrame waits for it, at most 2 s, outside SslMutex, and tries again
// with the same bytes, as OpenSSL asks.
bool FMcpBridgeWebSocket::SendRaw(const uint8* Data, int32 Length,
                                  int32& OutBytesSent) {
  OutBytesSent = 0;
#if WITH_SSL
  if (bUseTls && SslHandle) {
    int Result = 0;
    int ErrorCode = SSL_ERROR_NONE;
    {
      FScopeLock SslGuard(&SslMutex);
      ERR_clear_error();
      Result = SSL_write(SslHandle, Data, Length);
      ErrorCode = Result > 0 ? SSL_ERROR_NONE : SSL_get_error(SslHandle, Result);
    }
    bTlsSendWantsRead = ErrorCode == SSL_ERROR_WANT_READ;
    if (Result > 0) {
      OutBytesSent = Result;
      return true;
    }
    return ErrorCode == SSL_ERROR_WANT_READ || ErrorCode == SSL_ERROR_WANT_WRITE;
  }
#endif

  if (!Socket) {
    return false;
  }

  return Socket->Send(Data, Length, OutBytesSent);
}

// On the worker. A TLS read with nothing decrypted yet waits for the socket here, outside SslMutex, at most the 50 ms the
// plain path waits (ReceiveExact), and reads nothing (OutBytesRead 0): writes go meanwhile, and the caller sees bStopping.
bool FMcpBridgeWebSocket::RecvRaw(uint8* Data, int32 Length,
                                  int32& OutBytesRead) {
  OutBytesRead = 0;
#if WITH_SSL
  if (bUseTls && SslHandle) {
    int Result = 0;
    int ErrorCode = SSL_ERROR_NONE;
    {
      FScopeLock SslGuard(&SslMutex);
      ERR_clear_error();
      Result = SSL_read(SslHandle, Data, Length);
      ErrorCode = Result > 0 ? SSL_ERROR_NONE : SSL_get_error(SslHandle, Result);
    }
    if (Result > 0) {
      OutBytesRead = Result;
      return true;
    }
    if (ErrorCode == SSL_ERROR_WANT_READ || ErrorCode == SSL_ERROR_WANT_WRITE) {
      return WaitNativeSocket(ErrorCode == SSL_ERROR_WANT_WRITE, 0.05) >= 0;
    }
    return false;
  }
#endif

  if (!Socket) {
    return false;
  }

  return Socket->Recv(Data, Length, OutBytesRead);
}
