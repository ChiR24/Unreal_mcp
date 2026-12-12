// Copyright (c) 2025 EngineWire Contributors
// compile_stealth and audit_stealth (manage_ai): the guard written onto a Pawn Blueprint, standing on its ground
// (a Character's capsule half height above its route), then proved by the audit on the class it compiled to and the
// guards placed from it.
#include "Domains/AI/Stealth/McpStealth.h"
#include "Core/Routing/McpConsolidatedActionRouting.h"
#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "Domains/Play/Tests/McpPlayTests.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPAssetLoad.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

#include "Components/CapsuleComponent.h"
#include "Engine/Blueprint.h"
#include "GameFramework/Character.h"
#include "GameFramework/Pawn.h"

namespace McpStealth {
bool HandleStealth(UEngineWireSubsystem *Bridge, const FString &RequestId, const TSharedPtr<FJsonObject> &Payload, TSharedPtr<FMcpBridgeWebSocket> Socket) {
  const bool bCompile = McpConsolidatedActions::GetPayloadSubAction(Payload) == TEXT("compile_stealth");
  const auto Fail = [&](const FString &Why, const FString &Code) {
    Bridge->SendAutomationError(Socket, RequestId, Why, Code);
    return true;
  };
  UWorld *World = McpHandlerUtils::GetEditorWorld();
  if (!World) {
    return Fail(TEXT("No editor world"), TEXT("EDITOR_NOT_READY"));
  }
  FString Normalized, Why, Code;
  UBlueprint *Guard = LoadBlueprintAsset(GetJsonStringField(Payload, TEXT("blueprintPath")), Normalized, Why);
  if (!Guard) {
    return Fail(Why.IsEmpty() ? TEXT("blueprintPath must name the guard's Blueprint") : Why, TEXT("BLUEPRINT_NOT_FOUND"));
  }
  if (!Guard->ParentClass || !Guard->ParentClass->IsChildOf(APawn::StaticClass())) {
    return Fail(TEXT("A stealth guard is a Pawn: blueprintPath must name a Pawn or Character Blueprint"), TEXT("NOT_A_PAWN_BLUEPRINT"));
  }
  if (!bCompile) {
    const TSharedPtr<FJsonObject> Audit = McpStealth::Audit(*World, *Guard, Payload, Why, Code);
    Bridge->SendAutomationResponse(Socket, RequestId, Audit.IsValid(),
                                   Audit ? FString::Printf(TEXT("Stealth audited: %s"), *GetJsonStringField(Audit, TEXT("verdict"))) : Why, Audit, Audit ? FString() : Code);
    return true;
  }
  FSpec Spec;
  if (!ReadSpec(Payload, Spec, Why)) {
    return Fail(Why, TEXT("INVALID_ARGUMENT"));
  }
  const ACharacter *Character = Guard->GeneratedClass ? Cast<ACharacter>(Guard->GeneratedClass->GetDefaultObject()) : nullptr;
  Spec.GroundOffset = Character && Character->GetCapsuleComponent() ? Character->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() : 0.0;
  const McpBlueprintBehaviour::FSnapshot Before = McpBlueprintBehaviour::TakeSnapshot(Guard);
  const McpBlueprintBehaviour::FAuthorResult R = McpBlueprintBehaviour::Author(*Bridge, RequestId, Socket, Guard->GetPathName(), Recipe(Spec), &Before);
  if (!R.bApplied) {
    Bridge->SendAutomationResponse(Socket, RequestId, false, R.Message, R.Report, R.ErrorCode);
    return true;
  }
  const TSharedPtr<FJsonObject> Report = R.Report;
  for (const TCHAR *Field : {TEXT("results"), TEXT("nodeIds"), TEXT("stepCount"), TEXT("succeeded")}) {
    Report->RemoveField(Field);
  }
  Report->SetNumberField(TEXT("groundOffset"), Spec.GroundOffset);
  Report->SetNumberField(TEXT("routePoints"), Spec.Route.Num());
  const TSharedPtr<FJsonObject> Proof = McpStealth::Audit(*World, *Guard, Payload, Why, Code);
  if (!Proof) {
    return Fail(FString::Printf(TEXT("Stealth written, but the proof could not run: %s"), *Why), Code);
  }
  const FString Verdict = GetJsonStringField(Proof, TEXT("verdict"));
  Report->SetStringField(TEXT("verdict"), Verdict);
  Report->SetObjectField(TEXT("proof"), Proof);
  McpPlayTests::KeepCompiledInto(*Report, Payload, TEXT("manage_ai.compile_stealth"), Guard->GeneratedClass ? PlayFacts(*World, *Guard->GeneratedClass.Get()) : TArray<FString>(), 6.0);
  Bridge->SendAutomationResponse(Socket, RequestId, true,
                                 FString::Printf(TEXT("Stealth written: %s sees %g to %g cm in a %g degree cone, %s; proof %s."), *Guard->GetName(), Spec.Near, Spec.Far,
                                                 2 * Spec.Peripheral, Spec.Route.Num() >= 2 ? TEXT("patrolling") : TEXT("standing"), *Verdict),
                                 Report);
  return true;
}
} // namespace McpStealth
