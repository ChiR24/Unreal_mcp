// Copyright (c) 2025 EngineWire Contributors
// compile_camera_envelope and audit_camera_envelope (manage_character).
#include "Domains/Character/Envelope/McpCamEnvelope.h"
#include "Domains/Character/McpCharacterHandlers.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPAssetLoad.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

#include "Editor.h"
#include "Engine/Blueprint.h"
#include "GameFramework/Character.h"

namespace McpCharacterHandlers {
bool HandleCameraEnvelope(UEngineWireSubsystem *Self, const FString &RequestId, const TSharedPtr<FJsonObject> &Payload, FCharacterSocket Socket, bool bCompile) {
  UWorld *World = McpHandlerUtils::GetEditorWorld();
  FString Normalized, Why, Code;
  const FString Path = GetJsonStringField(Payload, TEXT("blueprintPath"));
  UBlueprint *Blueprint = Path.IsEmpty() ? nullptr : LoadBlueprintAsset(Path, Normalized, Why);
  if (!World || !Blueprint) {
    Self->SendAutomationError(Socket, RequestId, World ? (Why.IsEmpty() ? TEXT("blueprintPath must name a Blueprint") : Why) : TEXT("No editor world"),
                              World ? TEXT("BLUEPRINT_NOT_FOUND") : TEXT("EDITOR_NOT_READY"));
    return true;
  }
  if (!Blueprint->GeneratedClass || !Blueprint->GeneratedClass->IsChildOf(ACharacter::StaticClass())) {
    Self->SendAutomationError(Socket, RequestId, TEXT("A camera envelope is fitted to a Character Blueprint"), TEXT("NOT_A_CHARACTER_BLUEPRINT"));
    return true;
  }
  if (bCompile && GEditor && GEditor->IsPlaySessionInProgress()) {
    Self->SendAutomationError(Socket, RequestId, TEXT("Stop Play first: the Blueprint is compiled"), TEXT("PIE_ACTIVE"));
    return true;
  }
  const TSharedPtr<FJsonObject> Report = bCompile ? McpCamEnvelope::Compile(*World, *Blueprint, Payload, Why, Code) : MakeShared<FJsonObject>();
  const TSharedPtr<FJsonObject> Proof = Report ? McpCamEnvelope::Audit(*World, *Blueprint, Payload, Why, Code) : nullptr;
  if (!Report || !Proof) {
    Self->SendAutomationError(Socket, RequestId, Why, Code);
    return true;
  }
  const FString Verdict = GetJsonStringField(Proof, TEXT("verdict"));
  if (!bCompile) {
    Self->SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Camera envelope audited: %s"), *Verdict), Proof);
    return true;
  }
  Report->SetStringField(TEXT("verdict"), Verdict);
  Report->SetObjectField(TEXT("proof"), Proof);
  Self->SendAutomationResponse(Socket, RequestId, true,
                               FString::Printf(TEXT("Camera fitted: a %.0f cm arm, probe %.0f; proof %s."), GetJsonNumberField(Report, TEXT("armLength")),
                                               GetJsonNumberField(Report, TEXT("probeSize")), *Verdict),
                               Report);
  return true;
}
} // namespace McpCharacterHandlers
