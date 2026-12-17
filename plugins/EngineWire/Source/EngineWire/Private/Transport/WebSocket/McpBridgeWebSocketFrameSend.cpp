#include "Transport/WebSocket/McpBridgeWebSocket.h"

#include "EngineWireSubsystem.h"
#include "Transport/WebSocket/McpBridgeWebSocketPrivate.h"

#include "Containers/StringConv.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/ByteSwap.h"
#include "Misc/ScopeLock.h"
#include "Misc/ScopeTryLock.h"
#include "Misc/Timespan.h"
#include "Sockets.h"

namespace {
// FIN + OpCode, the payload length (7-bit, 16-bit or 64-bit form), then the payload.
// Server-to-client frames are never masked (RFC 6455 5.1).
TArray<uint8> BuildServerFrame(uint8 OpCode, const uint8 *Data, SIZE_T Length) {
  TArray<uint8> Frame;
  Frame.Add(0x80 | OpCode);
  if (Length <= 125) {
    Frame.Add(static_cast<uint8>(Length));
  } else if (Length <= 0xFFFF) {
    Frame.Add(126);
    const uint16 SizeShort = NETWORK_ORDER16(static_cast<uint16>(Length));
    Frame.Append(reinterpret_cast<const uint8 *>(&SizeShort), sizeof(uint16));
  } else {
    Frame.Add(127);
    const uint64 SizeLong = NETWORK_ORDER64(static_cast<uint64>(Length));
    Frame.Append(reinterpret_cast<const uint8 *>(&SizeLong), sizeof(uint64));
  }
  Frame.Append(Data, static_cast<int32>(Length));
  return Frame;
}
}

bool FMcpBridgeWebSocket::SendFrame(const TArray<uint8> &Frame, const double Seconds) {
  // A connection whose send failed sends nothing more: each log line to a dead subscriber failed and logged again.
  if (bSendFailed || (!Socket && !(bUseTls && SslHandle))) {
    return false;
  }

  int32 TotalBytesSent = 0;
  const int32 TotalBytesToSend = Frame.Num();

  // A peer that is gone or stopped reading ends its own connection; the connection manager then drops it (log
  // subscribers included) once its close lands. These lines are at Log level: the request running when a log line
  // went to a dead subscriber counted them as its own engine errors (#688).
  while (TotalBytesSent < TotalBytesToSend) {
    // Sends run on the game thread (replies, log lines to subscribers) and the worker (pongs, its close frame). A peer
    // that stops reading fills the send buffer, and a blocking send then held the editor until it read again: past a
    // short wait the connection ends, on a plain socket and under TLS alike.
    const int32 Ready = WaitToSend(Seconds);
    if (Ready == 0) {
      if (Seconds > 0.0) {
        UE_LOG(LogEngineWireSubsystem, Log, TEXT("A client stopped reading for %.0f s; closing its connection."), Seconds);
      }
      bSendFailed = true;
      Stop();
      return false;
    }
    int32 BytesSent = 0;
    // A TLS write the socket could not take sends nothing and is tried again once WaitToSend says it can go.
    if (Ready < 0 || !SendRaw(Frame.GetData() + TotalBytesSent, TotalBytesToSend - TotalBytesSent, BytesSent) ||
        (BytesSent <= 0 && !bUseTls)) {
      UE_LOG(LogEngineWireSubsystem, Log, TEXT("A send to a client failed after %d of %d bytes; closing its connection."),
             TotalBytesSent, TotalBytesToSend);
      bSendFailed = true;
      Stop();
      return false;
    }
    TotalBytesSent += BytesSent;
  }

  return true;
}
// Under SendMutex: whether the socket takes a write within Seconds (1), not (0), or is gone (-1). Under TLS OpenSSL holds
// the OS socket, waited on for what the last write that could not finish asked for.
int32 FMcpBridgeWebSocket::WaitToSend(const double Seconds) {
  if (Socket) {
    return Socket->Wait(ESocketWaitConditions::WaitForWrite, FTimespan::FromSeconds(Seconds)) ? 1 : 0;
  }
  return WaitNativeSocket(!bTlsSendWantsRead, Seconds);
}

bool FMcpBridgeWebSocket::SendTextFrame(const void *Data, SIZE_T Length) {
  const TArray<uint8> Frame =
      BuildServerFrame(McpBridgeWebSocket::OpCodeText, static_cast<const uint8 *>(Data), Length);
  FScopeLock Guard(&SendMutex);
  return SendFrame(Frame);
}

bool FMcpBridgeWebSocket::SendControlFrame(const uint8 ControlOpCode,
                                           const TArray<uint8> &Payload, const bool bOnlyIfFree) {
  // A control frame carries at most 125 payload bytes (RFC 6455 5.5).
  if (Payload.Num() > 125) {
    return false;
  }
  const TArray<uint8> Frame =
      BuildServerFrame(ControlOpCode & 0x0F, Payload.GetData(), Payload.Num());
  if (bOnlyIfFree) {
    // A write waiting on a peer that stopped reading holds SendMutex for up to 2 s: this frame is not worth that wait.
    FScopeTryLock Guard(&SendMutex);
    return Guard.IsLocked() && SendFrame(Frame, 0.0);
  }
  FScopeLock Guard(&SendMutex);
  return SendFrame(Frame);
}

// Tells an upgraded peer why it is being closed (RFC 6455 5.5.1: a 2-byte code, then
// UTF-8 reason). Without it the 4004/4005/4008/4403 codes the bridge closes with never
// left the process and the client saw an abnormal 1006. Once per socket; best effort, and with bOnlyIfFree never waited
// for (Close, from another thread).
void FMcpBridgeWebSocket::SendCloseFrame(int32 StatusCode, const FString &Reason, const bool bOnlyIfFree) {
  if (!bConnected || bCloseFrameSent.Exchange(true)) {
    return;
  }
  const uint16 Code = NETWORK_ORDER16(static_cast<uint16>(StatusCode));
  TArray<uint8> Payload(reinterpret_cast<const uint8 *>(&Code), sizeof(Code));
  const FTCHARToUTF8 ReasonUtf8(*Reason);
  Payload.Append(reinterpret_cast<const uint8 *>(ReasonUtf8.Get()), FMath::Min(ReasonUtf8.Length(), 123));
  SendControlFrame(McpBridgeWebSocket::OpCodeClose, Payload, bOnlyIfFree);
}
