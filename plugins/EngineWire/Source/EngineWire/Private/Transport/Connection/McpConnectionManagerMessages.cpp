#include "Transport/Connection/McpConnectionManagerPrivate.h"

#include "Core/Security/McpPrequeueGate.h"
#include "Misc/ScopeExit.h"

namespace {
// An automation_response refusal to this socket only. SendAutomationResponse also drops the id's reply route, which
// for a refused duplicate id is the first request's route.
void SendRefusalKeepingRoute(const TSharedPtr<FMcpBridgeWebSocket> &Socket, const FString &RequestId,
                             const TCHAR *Code, const TCHAR *Message) {
  TSharedRef<FJsonObject> Response = MakeShared<FJsonObject>();
  Response->SetStringField(TEXT("type"), TEXT("automation_response"));
  Response->SetStringField(TEXT("requestId"), RequestId);
  Response->SetBoolField(TEXT("success"), false);
  Response->SetStringField(TEXT("message"), Message);
  Response->SetStringField(TEXT("error"), Code);
  FString Serialized;
  FJsonSerializer::Serialize(Response, TJsonWriterFactory<>::Create(&Serialized));
  Socket->Send(Serialized);
}

// Sends {type: bridge_error, error: Code[, message]} and closes the socket with CloseCode.
void SendBridgeErrorAndClose(const TSharedPtr<FMcpBridgeWebSocket> &Socket, const TCHAR *Code,
                             const FString &Message, int32 CloseCode, const TCHAR *CloseReason) {
  TSharedRef<FJsonObject> Err = MakeShared<FJsonObject>();
  Err->SetStringField(TEXT("type"), TEXT("bridge_error"));
  Err->SetStringField(TEXT("error"), Code);
  if (!Message.IsEmpty())
    Err->SetStringField(TEXT("message"), Message);
  FString Serialized;
  FJsonSerializer::Serialize(Err, TJsonWriterFactory<>::Create(&Serialized));
  if (Socket.IsValid() && Socket->IsConnected()) {
    Socket->Send(Serialized);
    Socket->Close(CloseCode, CloseReason);
  }
}
}

void FMcpConnectionManager::HandleMessage(
    TSharedPtr<FMcpBridgeWebSocket> Socket, const FString &Message) {
  if (!Socket.IsValid())
    return;
  FMcpBridgeWebSocket *SocketPtr = Socket.Get();
  FString RateLimitReason;
  if (!UpdateRateLimit(SocketPtr, true, false, RateLimitReason)) {
    UE_LOG(LogEngineWireSubsystem, Warning,
           TEXT("Rate limit exceeded for incoming messages: %s"),
           *RateLimitReason);
    SendBridgeErrorAndClose(Socket, TEXT("RATE_LIMIT_EXCEEDED"), RateLimitReason, McpWsClose::RateLimited, TEXT("Rate limit exceeded"));
    return;
  }

  TSharedPtr<FJsonObject> RootObj;
  TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Message);
  if (!FJsonSerializer::Deserialize(Reader, RootObj) || !RootObj.IsValid()) {
    UE_LOG(LogEngineWireSubsystem, Warning,
           TEXT("Failed to parse incoming automation message JSON: %s"),
           *EngineWireSubsystemResponse::SanitizeForLog(Message));
    return;
  }

  FString Type;
  if (!RootObj->TryGetStringField(TEXT("type"), Type)) {
    UE_LOG(LogEngineWireSubsystem, Warning,
           TEXT("Incoming message missing 'type' field: %s"),
           *EngineWireSubsystemResponse::SanitizeForLog(Message));
    return;
  }

  if (Type.Equals(TEXT("automation_request"), ESearchCase::IgnoreCase)) {
    if (!UpdateRateLimit(SocketPtr, false, true, RateLimitReason)) {
      UE_LOG(LogEngineWireSubsystem, Warning,
             TEXT("Rate limit exceeded for automation requests: %s"),
             *RateLimitReason);
      SendBridgeErrorAndClose(Socket, TEXT("RATE_LIMIT_EXCEEDED"), RateLimitReason, McpWsClose::RateLimited, TEXT("Rate limit exceeded"));
      return;
    }

    FString RequestId;
    FString Action;
    RootObj->TryGetStringField(TEXT("requestId"), RequestId);
    RootObj->TryGetStringField(TEXT("action"), Action);
    TSharedPtr<FJsonObject> Payload = nullptr;
    const TSharedPtr<FJsonValue> *PayloadVal =
        RootObj->Values.Find(TEXT("payload"));
    if (PayloadVal && (*PayloadVal)->Type == EJson::Object) {
      Payload = (*PayloadVal)->AsObject();
      // A leading underscore marks a field a handler sets for its own retry (_settleRound, _windowRestoredForCapture):
      // the native door refuses one as undeclared, and this door drops it, so a caller cannot forge the server's state.
      TArray<FString> Internal;
      for (const auto &Field : Payload->Values) {
        if (Field.Key.Len() > 0 && (*Field.Key)[0] == TEXT('_')) {
          Internal.Emplace(*Field.Key);
        }
      }
      for (const FString &Key : Internal) {
        Payload->RemoveField(Key);
      }
    } else if (PayloadVal) {
      UE_LOG(LogEngineWireSubsystem, Warning,
             TEXT("automation_request payload must be a JSON object."));
      return;
    }

    if (RequestId.IsEmpty() || Action.IsEmpty()) {
      UE_LOG(LogEngineWireSubsystem, Warning,
             TEXT("automation_request missing requestId or action: %s"),
             *EngineWireSubsystemResponse::SanitizeForLog(Message));
      return;
    }

    if (RequestId.Len() > McpBridgeMaxIdChars || Action.Len() > McpBridgeMaxIdChars) {
      UE_LOG(LogEngineWireSubsystem, Warning,
             TEXT("automation_request fields exceed expected size."));
      return;
    }

    bool bIsAuthenticated = false;
    if (SocketPtr) {
      FScopeLock Lock(&AuthSocketsMutex);
      bIsAuthenticated = AuthenticatedSockets.Contains(SocketPtr);
    }
    if (!bIsAuthenticated) {
      UE_LOG(LogEngineWireSubsystem, Warning,
             TEXT("Automation request received before bridge_hello handshake."));
      SendBridgeErrorAndClose(Socket, TEXT("HANDSHAKE_REQUIRED"), FString(), McpWsClose::HandshakeRequired, TEXT("Handshake required"));
      return;
    }

    // '#' is the server's: it joins a request's id to the ids of the steps it runs for that request (a script's steps, a
    // batch's items), which are held, undone and answered as that request's. A caller's id with one could pass for a step
    // of another request, so it is refused before anything is kept for it.
    if (RequestId.Contains(TEXT("#"))) {
      SendRefusalKeepingRoute(Socket, RequestId, TEXT("INVALID_REQUEST_ID"),
                              TEXT("A requestId may not contain '#'; nothing ran. Send the request under an id without it."));
      return;
    }

    // Log incoming request: action + filtered payload (exclude type/requestId)
    if (!McpIsEngineLoggedAction(Action)) {
      FString PayloadPreview = PreviewJsonFields(Payload, 50, true);
      if (Payload.IsValid() && PayloadPreview.IsEmpty())
        PayloadPreview = TEXT("{}");
      UE_LOG(LogEngineWireSubsystem, Log,
             TEXT("Request: %s %s"),
             *Action,
             *PayloadPreview.Left(200));
    }

    // A requestId names one request until its reply. A second request under the same id took over the first's reply
    // route and cancellation, and replaced the principal the first one's in-process steps are authorized for.
    FMcpCapabilityPrincipal InFlight;
    bool bIdInUse = McpPrequeueGate::FindRequestPrincipal(RequestId, InFlight);
    {
      FScopeLock Lock(&PendingRequestsMutex);
      bIdInUse |= PendingRequestsToSockets.Contains(RequestId);
    }
    if (bIdInUse) {
      SendRefusalKeepingRoute(Socket, RequestId, TEXT("REQUEST_ID_IN_USE"),
                              TEXT("A request with this requestId is still running; send each request under a new id."));
      return;
    }

    if (!AuthorizeAutomationRequest(Socket, RootObj)) {
      return;
    }
    // The gate keeps the caller until the call ends; a refusal answered here, before the subsystem has the call, ends it.
    bool bHandedOver = false;
    ON_SCOPE_EXIT { if (!bHandedOver) { McpPrequeueGate::ForgetRequestPrincipal(RequestId); } };

    FMcpExpectedRevisionsParseResult ParsedRevisions =
        FMcpLiveStateRevisions::ParseExpectedRevisions(
            RootObj->TryGetField(TEXT("expectedRevisions")));
    if (!ParsedRevisions.bSuccess) {
      SendAutomationResponse(
          Socket, RequestId, false, ParsedRevisions.Message, nullptr,
          ParsedRevisions.ErrorCode);
      return;
    }
    FMcpExpectedRevisions ExpectedRevisions =
        MoveTemp(ParsedRevisions.Revisions);

    // Map request to socket for response routing
    {
      FScopeLock Lock(&PendingRequestsMutex);
      PendingRequestsToSockets.Add(RequestId, Socket);
    }

    // Dispatch to subsystem via callback
    if (OnMessageReceived.IsBound()) {
      bHandedOver = true;
      OnMessageReceived.Execute(
          RequestId, Action, Payload, Socket, ExpectedRevisions);
    }
    return;
  }

  if (Type.Equals(TEXT("cancel_request"), ESearchCase::IgnoreCase)) {
    FString RequestId;
    RootObj->TryGetStringField(TEXT("requestId"), RequestId);
    HandleCancelRequest(Socket, RequestId);
    return;
  }

  if (Type.Equals(TEXT("bridge_hello"), ESearchCase::IgnoreCase)) {
    FString ReceivedToken;
    RootObj->TryGetStringField(TEXT("capabilityToken"), ReceivedToken);
    // Legacy-compat input only, NOT the decision: the authority layer scans every
    // configured candidate in constant time, so scoped tokens authenticate here too.
    const bool bLegacyTokenMatch =
        McpConstantTimeTokenEquals(ReceivedToken, CapabilityToken);
    if (!AuthenticateSocketPrincipal(SocketPtr, ReceivedToken,
                                     bLegacyTokenMatch)) {
      if (SocketPtr) {
        {
          FScopeLock Lock(&AuthSocketsMutex);
          AuthenticatedSockets.Remove(SocketPtr);
        }
        // A second bridge_hello with a bad token must not leave the principal
        // the FIRST one bound still sitting in the map. The close below usually
        // reaches the disconnect handler that forgets it, but only while the
        // socket is still connected -- this path must not depend on that.
        ForgetSocketPrincipal(SocketPtr);
      }
      SendBridgeErrorAndClose(Socket, TEXT("INVALID_CAPABILITY_TOKEN"), FString(), McpWsClose::InvalidCapabilityToken, TEXT("Invalid capability token"));
      return;
    }

    if (SocketPtr) {
      FScopeLock Lock(&AuthSocketsMutex);
      AuthenticatedSockets.Add(SocketPtr);
    }

    SendBridgeAck(Socket, SocketPtr);
  }
}

bool FMcpConnectionManager::UpdateRateLimit(FMcpBridgeWebSocket* SocketPtr,
                                           bool bIncrementMessage,
                                           bool bIncrementAutomation,
                                           FString& OutReason) {
  if (!SocketPtr) {
    return true;
  }

  if (MaxMessagesPerMinute <= 0 && MaxAutomationRequestsPerMinute <= 0) {
    return true;
  }

  FScopeLock Lock(&RateLimitMutex);

  const double NowSeconds = FPlatformTime::Seconds();
  FSocketRateState& State = SocketRateLimits.FindOrAdd(SocketPtr);
  if (State.WindowStartSeconds <= 0.0) {
    State.WindowStartSeconds = NowSeconds;
  }

  if ((NowSeconds - State.WindowStartSeconds) >= 60.0) {
    State.WindowStartSeconds = NowSeconds;
    State.MessageCount = 0;
    State.AutomationRequestCount = 0;
  }

  if (bIncrementMessage) {
    ++State.MessageCount;
  }
  if (bIncrementAutomation) {
    ++State.AutomationRequestCount;
  }

  if (MaxMessagesPerMinute > 0 && State.MessageCount > MaxMessagesPerMinute) {
    OutReason = FString::Printf(TEXT("message rate %d/%d per minute"),
                                State.MessageCount, MaxMessagesPerMinute);
    return false;
  }

  if (bIncrementAutomation && MaxAutomationRequestsPerMinute > 0 &&
      State.AutomationRequestCount > MaxAutomationRequestsPerMinute) {
    OutReason = FString::Printf(TEXT("automation request rate %d/%d per minute"),
                                State.AutomationRequestCount,
                                MaxAutomationRequestsPerMinute);
    return false;
  }

  return true;
}
