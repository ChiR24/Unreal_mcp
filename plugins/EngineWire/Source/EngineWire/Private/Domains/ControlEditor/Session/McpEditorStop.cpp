// McpEditorStop.cpp: control_editor stop ends the running Play; one the user started, only when they asked for that.
#include "EngineWireSubsystem.h"

#include "Containers/Ticker.h"
#include "Domains/Play/McpPlaySession.h"
#include "Editor.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "HAL/PlatformTime.h"

bool UEngineWireSubsystem::HandleControlEditorStop(
    const FString &RequestId, const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket) {
  if (!McpHandlerUtils::IsPlaySessionRunning()) {
    TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
    Resp->SetBoolField(TEXT("alreadyStopped"), true);
    SendAutomationResponse(Socket, RequestId, true, TEXT("Play session not active"), Resp, FString());
    return true;
  }
  // Who sends it means the Play they know of, and the user may have ended that one and started their own.
  if (!McpPlaySession::RunsForCall() && !GetJsonBoolField(Payload, TEXT("userAsked"))) {
    SendAutomationError(Socket, RequestId, McpPlaySession::WhosePlay(FString(), FString()) + TEXT(" It goes on. If the user asked you to end it, send userAsked true."), TEXT("PIE_ACTIVE"));
    return true;
  }

  GEditor->RequestEndPlayMap();
  // The session ends on a later editor tick, seconds later in a minimized editor, so "stopped" came back while the
  // play world still ran and the next edit could land in it and be thrown away. Reply once it has gone.
  TWeakObjectPtr<UEngineWireSubsystem> WeakThis(this);
  const double Deadline = FPlatformTime::Seconds() + 20.0;
  FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([WeakThis, Socket, RequestId, Deadline](float) {
    const bool bStopped = !McpHandlerUtils::IsPlaySessionRunning();
    if (!WeakThis.IsValid() || (!bStopped && FPlatformTime::Seconds() < Deadline)) {
      return WeakThis.IsValid();
    }
    // Answered from the core ticker, after the dispatch ended: inside the request's brackets again (principal, change
    // watch, undo block, journal), which a reply sent straight from here would skip.
    WeakThis->RunLatentReply(RequestId, TEXT("control_editor stop"), [Self = WeakThis.Get(), Socket, RequestId, bStopped]() {
      TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
      Resp->SetBoolField(TEXT("success"), bStopped);
      Self->SendAutomationResponse(Socket, RequestId, bStopped,
          bStopped ? TEXT("Play in Editor stopped") : TEXT("Play in Editor was asked to stop but still ran after 20 s"),
          Resp, bStopped ? FString() : TEXT("PIE_STOP_TIMEOUT"));
    });
    return false;
  }), 0.0f);
  return true;
}
