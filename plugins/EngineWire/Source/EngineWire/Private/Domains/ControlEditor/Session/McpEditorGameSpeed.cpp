#include "Domains/ControlEditor/McpEditorSupport.h"

#include "GameFramework/WorldSettings.h"

bool UEngineWireSubsystem::HandleControlEditorSetGameSpeed(
    const FString &RequestId, const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket) {
  double Speed = GetJsonNumberField(Payload, TEXT("speed"), 1.0);
  if (Speed <= 0.0 || Speed > 20.0) {
    SendStandardErrorResponse(this, Socket, RequestId, TEXT("INVALID_ARGUMENT"),
                              TEXT("speed must be greater than 0 and no more than 20"), nullptr);
    return true;
  }

  // A running game only: in edit mode this wrote Time Dilation into the level's
  // own World Settings, which changed nothing on screen and shipped with the
  // next level save.
  UWorld* World = McpHandlerUtils::GetPlayWorld();
  if (!World || !World->GetWorldSettings()) {
    SendStandardErrorResponse(this, Socket, RequestId, TEXT("NO_ACTIVE_SESSION"),
                              TEXT("set_game_speed changes a running game's clock; start Play In Editor first (control_editor play)."), nullptr);
    return true;
  }

  World->GetWorldSettings()->SetTimeDilation(static_cast<float>(Speed));

  TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
  // The dilation the world now holds (SetTimeDilation clamps to the game's limits), not the one asked for.
  Resp->SetNumberField(TEXT("speed"), World->GetWorldSettings()->TimeDilation);
  Resp->SetNumberField(TEXT("timeDilation"), World->GetWorldSettings()->GetEffectiveTimeDilation());
  SendAutomationResponse(Socket, RequestId, true, TEXT("Game speed set"), Resp, FString());
  return true;
}
