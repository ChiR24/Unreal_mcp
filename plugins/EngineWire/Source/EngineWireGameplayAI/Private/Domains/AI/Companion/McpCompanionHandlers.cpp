// Copyright (c) 2025 EngineWire Contributors
// compile_companion and audit_companion (manage_ai): the companion written onto a Character Blueprint (its half height
// read from its capsule, an AI controller set to possess it placed or spawned), a mount's key and functions after it
// (with walk and look controls first when the Character has none, since a ridden mount is steered), then proved by the
// audit on the class it compiled to and the companions placed from it.
#include "Domains/AI/Companion/McpCompanion.h"
#include "Core/Routing/McpConsolidatedActionRouting.h"
#include "Domains/Play/Tests/McpPlayTests.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Domains/Blueprint/McpBPDecls.h"
#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPAssetLoad.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Safety/McpSafeOperationsAssetSave.h"

#include "Components/CapsuleComponent.h"
#include "Engine/Blueprint.h"
#include "GameFramework/Character.h"

namespace McpCompanion {
namespace {
// Walk and look controls, as add_controls writes them; the mapping context its keys went into.
bool AddControls(UEngineWireSubsystem &Bridge, const FString &RequestId, const FString &Path, const TSharedPtr<FJsonObject> &Payload, FString &OutContext, FString &OutWhy) {
  const TSharedPtr<FJsonObject> Controls = MakeShared<FJsonObject>();
  Controls->SetStringField(TEXT("blueprintPath"), Path);
  if (Payload->HasField(TEXT("mappingContextPath"))) {
    Controls->SetStringField(TEXT("mappingContextPath"), GetJsonStringField(Payload, TEXT("mappingContextPath")));
  }
  const FString Id = RequestId + TEXT("#controls");
  const FMcpCapturedResponse Reply = McpCaptureResponse(Id, [&] {
    McpBlueprintHandlers::HandleBlueprintAddControls(McpBlueprintHandlers::BuildBlueprintActionContext(Bridge, Id, TEXT("add_controls"), Controls, nullptr));
  });
  OutContext = Reply.Result.IsValid() ? GetJsonStringField(Reply.Result, TEXT("mappingContextPath")) : FString();
  OutWhy = Reply.Message.IsEmpty() ? TEXT("add_controls sent no reply") : Reply.Message;
  return Reply.bSuccess;
}

void Strip(const TSharedPtr<FJsonObject> &Report) {
  for (const TCHAR *Field : {TEXT("results"), TEXT("nodeIds"), TEXT("stepCount"), TEXT("succeeded")}) {
    Report->RemoveField(Field);
  }
}
} // namespace

bool HandleCompanion(UEngineWireSubsystem *Bridge, const FString &RequestId, const TSharedPtr<FJsonObject> &Payload, TSharedPtr<FMcpBridgeWebSocket> Socket) {
  const bool bCompile = McpConsolidatedActions::GetPayloadSubAction(Payload) == TEXT("compile_companion");
  const auto Fail = [&](const FString &Why, const FString &Code) {
    Bridge->SendAutomationError(Socket, RequestId, Why, Code);
    return true;
  };
  UWorld *World = McpHandlerUtils::GetEditorWorld();
  if (!World) {
    return Fail(TEXT("No editor world"), TEXT("EDITOR_NOT_READY"));
  }
  FString Normalized, Why, Code;
  UBlueprint *Companion = LoadBlueprintAsset(GetJsonStringField(Payload, TEXT("blueprintPath")), Normalized, Why);
  if (!Companion) {
    return Fail(Why.IsEmpty() ? TEXT("blueprintPath must name the companion's Blueprint") : Why, TEXT("BLUEPRINT_NOT_FOUND"));
  }
  if (!Companion->ParentClass || !Companion->ParentClass->IsChildOf(ACharacter::StaticClass())) {
    return Fail(TEXT("A companion walks the nav mesh: blueprintPath must name a Character Blueprint"), TEXT("NOT_A_CHARACTER_BLUEPRINT"));
  }
  if (!bCompile) {
    const TSharedPtr<FJsonObject> Audit = McpCompanion::Audit(*World, *Companion, Payload, Why, Code);
    Bridge->SendAutomationResponse(Socket, RequestId, Audit.IsValid(),
                                   Audit ? FString::Printf(TEXT("Companion audited: %s"), *GetJsonStringField(Audit, TEXT("verdict"))) : Why, Audit, Audit ? FString() : Code);
    return true;
  }
  FSpec Spec;
  if (!ReadSpec(Payload, Spec, Why)) {
    return Fail(Why, TEXT("INVALID_ARGUMENT"));
  }
  const FString Key = GetJsonStringField(Payload, TEXT("mountKey"), TEXT("E"));
  if (Spec.bMount && !FKey(FName(*Key)).IsValid()) {
    return Fail(FString::Printf(TEXT("mountKey '%s' is not a key name (E, F, Gamepad_FaceButton_Top)"), *Key), TEXT("INVALID_ARGUMENT"));
  }
  ACharacter *Defaults = Companion->GeneratedClass ? Cast<ACharacter>(Companion->GeneratedClass->GetDefaultObject()) : nullptr;
  Spec.HalfHeight = Defaults && Defaults->GetCapsuleComponent() ? Defaults->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() : Spec.HalfHeight;
  const FString Path = Companion->GetPathName();
  const McpBlueprintBehaviour::FSnapshot Before = McpBlueprintBehaviour::TakeSnapshot(Companion);
  FString Context = GetJsonStringField(Payload, TEXT("mappingContextPath"));
  const bool bControls = Spec.bMount && McpBlueprintBehaviour::FindOwned(Companion, TEXT("Move")).Num() == 0;
  if (bControls && !AddControls(*Bridge, RequestId, Path, Payload, Context, Why)) {
    return Fail(FString::Printf(TEXT("A mount is steered, but its controls could not be written: %s"), *Why), TEXT("CONTROLS_FAILED"));
  }
  McpBlueprintBehaviour::FAuthorResult R = McpBlueprintBehaviour::Author(*Bridge, RequestId, Socket, Path, Recipe(Spec), &Before);
  const TSharedPtr<FJsonObject> Report = R.Report;
  if (R.bApplied && Spec.bMount) {
    R = McpBlueprintBehaviour::Author(*Bridge, RequestId, Socket, Path, MountRecipe(Key), &Before);
    Report->SetStringField(TEXT("mountKey"), Key);
    if (!Context.IsEmpty()) {
      Report->SetStringField(TEXT("mappingContextPath"), Context);
    }
    Report->SetBoolField(TEXT("controlsAdded"), bControls);
  }
  if (!R.bApplied) {
    Bridge->SendAutomationResponse(Socket, RequestId, false, R.Message, R.Report, R.ErrorCode);
    return true;
  }
  // Placed or spawned, it gets its AI controller (the class's own, AAIController by default) to walk the nav mesh.
  if (ACharacter *Compiled = Companion->GeneratedClass ? Cast<ACharacter>(Companion->GeneratedClass->GetDefaultObject()) : nullptr) {
    Compiled->Modify();
    Compiled->AutoPossessAI = EAutoPossessAI::PlacedInWorldOrSpawned;
    Companion->MarkPackageDirty();
    // The authored graphs were saved; this setting, made after them, is saved too (it was left only in memory).
    McpSafeOperations::McpSafeAssetSave(Companion);
  }
  Strip(Report);
  Report->SetNumberField(TEXT("halfHeight"), Spec.HalfHeight);
  Report->SetBoolField(TEXT("mount"), Spec.bMount);
  // The companion and its controls are written either way: a proof that cannot be staged makes the verdict
  // inconclusive, with why, rather than a failure over changes already made.
  const TSharedPtr<FJsonObject> Proof = McpCompanion::Audit(*World, *Companion, Payload, Why, Code);
  const FString Verdict = Proof ? GetJsonStringField(Proof, TEXT("verdict")) : FString(TEXT("inconclusive"));
  Report->SetStringField(TEXT("verdict"), Verdict);
  if (Proof) {
    Report->SetObjectField(TEXT("proof"), Proof);
  } else {
    Report->SetStringField(TEXT("proofWhy"), FString::Printf(TEXT("%s (%s)"), *Why, *Code));
  }
  McpPlayTests::KeepCompiledInto(*Report, Payload, TEXT("manage_ai.compile_companion"), Companion->GeneratedClass ? PlayFacts(*World, *Companion->GeneratedClass.Get()) : TArray<FString>(), 6.0);
  Bridge->SendAutomationResponse(Socket, RequestId, true,
                                 FString::Printf(TEXT("Companion written: %s keeps %g cm behind and %g cm beside its leader, runs past %g cm, teleports past %g cm unseen%s; "
                                                      "proof %s."),
                                                 *Companion->GetName(), -Spec.Forward, Spec.Right, Spec.RunAt, Spec.Leash,
                                                 Spec.bMount ? *FString::Printf(TEXT(", and %s mounts it"), *Key) : TEXT(""), *Verdict),
                                 Report);
  return true;
}
} // namespace McpCompanion
