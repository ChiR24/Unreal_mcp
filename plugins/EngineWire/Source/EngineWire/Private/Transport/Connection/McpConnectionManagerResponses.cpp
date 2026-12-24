#include "Transport/Connection/McpConnectionManagerPrivate.h"
#include "Foundation/McpLiveStateRevisions.h"

void FMcpConnectionManager::SetLogSubscription(
    TSharedPtr<FMcpBridgeWebSocket> Socket, const bool bSubscribed) {
  if (!Socket.IsValid()) {
    return;
  }

  FScopeLock Lock(&LogSubscribersMutex);
  if (bSubscribed) {
    LogSubscriberSockets.Add(Socket.Get());
  } else {
    LogSubscriberSockets.Remove(Socket.Get());
  }
}

bool FMcpConnectionManager::HasLogSubscribers() const {
  FScopeLock Lock(&LogSubscribersMutex);
  return LogSubscriberSockets.Num() > 0;
}

TArray<TSharedPtr<FMcpBridgeWebSocket>> FMcpConnectionManager::LogRecipients(
    TFunctionRef<bool(const FMcpCapabilityPrincipal &)> MayRead) {
  TArray<TSharedPtr<FMcpBridgeWebSocket>> Subscribers;
  {
    FScopeLock Lock(&LogSubscribersMutex);
    for (const TSharedPtr<FMcpBridgeWebSocket> &Sock : ActiveSockets) {
      if (Sock.IsValid() && LogSubscriberSockets.Contains(Sock.Get())) {
        Subscribers.Add(Sock);
      }
    }
  }
  if (Subscribers.IsEmpty()) {
    return Subscribers;
  }
  // Each socket is sent only what its own principal may read (every subscriber was sent every line, so a socket held
  // to /Game/TeamA heard what Team B did), and one with no principal on record nothing (outside the subscribers' lock:
  // AuthSocketsMutex is taken alone). One whose authority changed since it authenticated (a narrowed profile, a
  // replaced token file) is sent nothing either, as its request is refused (AuthorizeAutomationRequest), and its
  // subscription ends as that refusal ends it: it was heard under the old prefixes until it next sent a request. The
  // revision a stat of the token file tells, not a request's: a request's reads the file, and this runs once per log
  // line. A file replaced before this line is seen by it all the same, since the stat then differs.
  const uint32 Current = McpCapabilityPrincipal::StatAuthorityRevision(*GetDefault<UEngineWireSettings>());
  TArray<FMcpBridgeWebSocket *> Stale;
  Subscribers.RemoveAll([this, MayRead, Current, &Stale](const TSharedPtr<FMcpBridgeWebSocket> &Sock) {
    FMcpCapabilityPrincipal Principal;
    if (!FindLiveSocketPrincipal(Sock.Get(), Principal)) {
      return true;
    }
    if (Principal.AuthorityRevision != Current) {
      Stale.Add(Sock.Get());
      return true;
    }
    return !MayRead(Principal);
  });
  if (!Stale.IsEmpty()) {
    FScopeLock Lock(&LogSubscribersMutex);
    for (FMcpBridgeWebSocket *Sock : Stale) {
      LogSubscriberSockets.Remove(Sock);
    }
  }
  return Subscribers;
}

bool FMcpConnectionManager::SendRawMessageToLogSubscribers(
    const FString &Message, TFunctionRef<bool(const FMcpCapabilityPrincipal &)> MayRead) {
  if (Message.IsEmpty()) {
    return false;
  }
  bool bSent = false;
  for (const TSharedPtr<FMcpBridgeWebSocket> &Sock : LogRecipients(MayRead)) {
    if (Sock->IsConnected() && Sock->Send(Message)) {
      bSent = true;
    }
  }
  return bSent;
}

void FMcpConnectionManager::RegisterRequestSocket(
    const FString &RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket) {
  if (!RequestId.IsEmpty() && Socket.IsValid()) {
    FScopeLock Lock(&PendingRequestsMutex);
    PendingRequestsToSockets.Add(RequestId, Socket);
  }
}

bool FMcpConnectionManager::SendAutomationResponse(
    TSharedPtr<FMcpBridgeWebSocket> TargetSocket, const FString &RequestId,
    bool bSuccess, const FString &Message,
    const TSharedPtr<FJsonObject> &Result, const FString &ErrorCode) {
  TSharedRef<FJsonObject> Response = MakeShared<FJsonObject>();
  Response->SetStringField(TEXT("type"), TEXT("automation_response"));
  Response->SetStringField(TEXT("requestId"), RequestId);
  Response->SetBoolField(TEXT("success"), bSuccess);
  if (!Message.IsEmpty())
    Response->SetStringField(TEXT("message"), Message);
  // error is always present, empty on success.
  Response->SetStringField(TEXT("error"), ErrorCode);
  if (Result.IsValid())
    Response->SetObjectField(TEXT("result"), Result.ToSharedRef());
  // A caller held to content paths is told the revisions of what lies inside them, never counts another team's edits
  // move (FMcpLiveStateRevisions::SnapshotFor).
  FMcpCapabilityPrincipal Caller;
  const bool bKnown = TargetSocket.IsValid() && FindLiveSocketPrincipal(TargetSocket.Get(), Caller);
  const FMcpLiveStateRevisionSnapshot Snapshot =
      FMcpLiveStateRevisions::Get().SnapshotFor(bKnown ? Caller.AllowedPathPrefixes : TArray<FString>());
  Response->SetObjectField(TEXT("liveRevisions"), Snapshot.ToJson());

  FString Serialized;
  const TSharedRef<TJsonWriter<>> Writer =
      TJsonWriterFactory<>::Create(&Serialized);
  FJsonSerializer::Serialize(Response, Writer);

  const FString* KnownAction = ActiveRequestActions.Find(RequestId);
  const FString ActionName = KnownAction ? *KnownAction : TEXT("unknown");

  // Log result with actual values for verification
  if (!McpIsEngineLoggedAction(ActionName)) {
    const FString Fields = PreviewJsonFields(Result, 40, false);
    const FString ResultPreview = Fields.IsEmpty() ? FString() : FString::Printf(TEXT(" (%s)"), *Fields);
    UE_LOG(LogEngineWireSubsystem, Log,
           TEXT("Response: %s %s%s%s"),
           *ActionName,
           bSuccess ? TEXT("OK") : TEXT("FAILED"),
           !Message.IsEmpty() ? *FString::Printf(TEXT(" \"%s\""), *Message.Left(80)) : TEXT(""),
           *ResultPreview);
  }

  RecordAutomationTelemetry(RequestId, bSuccess, Message, ErrorCode);

  // Deliver on the response's own socket, falling back to the socket the
  // request arrived on. Deliberately not retried: TargetSocket, MappedSocket
  // and Serialized are all invariant here and this runs on the game thread, so
  // a second immediate pass would call the same Send() with the same bytes and
  // fail the same way. (This was a 3-attempt loop that did exactly that.)
  bool bSent = false;

  TSharedPtr<FMcpBridgeWebSocket> MappedSocket;
  {
    FScopeLock Lock(&PendingRequestsMutex);
    if (TSharedPtr<FMcpBridgeWebSocket> *Found =
            PendingRequestsToSockets.Find(RequestId)) {
      MappedSocket = *Found;
    }
  }

  if (TargetSocket.IsValid() && TargetSocket->IsConnected()) {
    bSent = TargetSocket->Send(Serialized);
  }

  if (!bSent && MappedSocket != TargetSocket &&
      MappedSocket.IsValid() && MappedSocket->IsConnected()) {
    bSent = MappedSocket->Send(Serialized);
  }

  if (!bSent) {
    UE_LOG(LogEngineWireSubsystem, Warning,
           TEXT("Failed to deliver automation_response to its originating socket for RequestId=%s"),
           *RequestId);
  }

  {
    FScopeLock Lock(&PendingRequestsMutex);
    PendingRequestsToSockets.Remove(RequestId);
  }
  return bSent;
}

void FMcpConnectionManager::SendProgressUpdate(
    const FString& RequestId, float Percent, const FString& Message, bool bStillWorking) {
  TSharedRef<FJsonObject> Update = MakeShared<FJsonObject>();
  Update->SetStringField(TEXT("type"), TEXT("progress_update"));
  Update->SetStringField(TEXT("requestId"), RequestId);

  if (Percent >= 0.0f) {
    Update->SetNumberField(TEXT("percent"), Percent);
  }

  if (!Message.IsEmpty()) {
    Update->SetStringField(TEXT("message"), Message);
  }

  Update->SetBoolField(TEXT("stillWorking"), bStillWorking);

  Update->SetStringField(TEXT("timestamp"), FDateTime::UtcNow().ToIso8601());

  FString Serialized;
  const TSharedRef<TJsonWriter<>> Writer =
      TJsonWriterFactory<>::Create(&Serialized);
  FJsonSerializer::Serialize(Update, Writer);

  // Find the socket for this request and send the progress update
  TSharedPtr<FMcpBridgeWebSocket> TargetSocket;
  {
    FScopeLock Lock(&PendingRequestsMutex);
    if (TSharedPtr<FMcpBridgeWebSocket>* Found = PendingRequestsToSockets.Find(RequestId)) {
      TargetSocket = *Found;
    }
  }

  if (TargetSocket.IsValid() && TargetSocket->IsConnected()) {
    if (!TargetSocket->Send(Serialized)) {
      UE_LOG(LogEngineWireSubsystem, Verbose,
             TEXT("Failed to send progress update for RequestId=%s"),
             *RequestId);
    } else {
      // Verbose logging only for progress updates to avoid flooding logs
      UE_LOG(LogEngineWireSubsystem, Verbose,
             TEXT("Progress update for %s: %.1f%% %s"),
             *RequestId, Percent, *Message.Left(40));
    }
  }
}
