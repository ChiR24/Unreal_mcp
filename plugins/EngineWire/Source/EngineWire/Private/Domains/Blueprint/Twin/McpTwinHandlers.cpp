// Copyright (c) 2025 EngineWire Contributors
// compile_digital_twin and audit_digital_twin (manage_blueprint): MQTT data written into an Actor Blueprint as a twin
// of level actors, the twin placed with its targets set, and proved by the audit on the class it compiled to.
#include "Domains/Blueprint/McpBPActionContext.h"
#include "Domains/Blueprint/Twin/McpTwin.h"
#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "Foundation/BridgeHelpers/Actors/McpActorSpawnHelpers.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPAssetLoad.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/McpScopedEditorTransaction.h"

#include "Components/SceneComponent.h"
#include "Engine/Blueprint.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Kismet2/BlueprintEditorUtils.h"

namespace McpBlueprintHandlers {
namespace {
UBlueprint *TwinBlueprint(const FBlueprintActionContext &Context, FString &Normalized) {
  MCP_BLUEPRINT_ACTION_LOCALS(Context);
  const FString Path = ResolveBlueprintRequestedPath();
  FString Error;
  UBlueprint *Blueprint = Path.IsEmpty() ? nullptr : LoadBlueprintAsset(Path, Normalized, Error);
  if (!Blueprint || !FBlueprintEditorUtils::IsActorBased(Blueprint)) {
    Bridge.SendAutomationError(RequestingSocket, RequestId,
                               Blueprint ? TEXT("A digital twin is an Actor Blueprint placed in the level") : (Error.IsEmpty() ? TEXT("blueprintPath must name a Blueprint") : *Error),
                               Blueprint ? TEXT("NOT_AN_ACTOR_BLUEPRINT") : TEXT("BLUEPRINT_NOT_FOUND"));
    return nullptr;
  }
  Normalized = Normalized.IsEmpty() ? Path : Normalized;
  return Blueprint;
}

// The placed twin: the actor named, else the first of its class.
AActor *PlacedTwin(UWorld &World, UClass *Class, const FString &Name) {
  AActor *Named = Name.IsEmpty() ? nullptr : FindActorByNameInWorldForMcp(&World, Name, true);
  if (Named || !Name.IsEmpty()) {
    return Named && Named->IsA(Class) ? Named : nullptr;
  }
  TActorIterator<AActor> It(&World, Class);
  return It ? *It : nullptr;
}
} // namespace

bool HandleBlueprintDigitalTwin(const FBlueprintActionContext &Context) {
  MCP_BLUEPRINT_ACTION_LOCALS(Context);
  const bool bCompile = ActionMatchesPattern(TEXT("compile_digital_twin"));
  if (!bCompile && !ActionMatchesPattern(TEXT("audit_digital_twin"))) {
    return false;
  }
  UWorld *World = McpHandlerUtils::GetEditorWorld();
  if (!FindObject<UClass>(nullptr, TEXT("/Script/MQTTCore.MQTTClientObject")) || !World) {
    Bridge.SendAutomationError(RequestingSocket, RequestId,
                               World ? TEXT("The engine's MQTT plugin (Protocols, experimental) is not enabled: enable it for the project and restart the editor")
                                     : TEXT("No editor world"),
                               World ? TEXT("PLUGIN_REQUIRED") : TEXT("EDITOR_NOT_READY"));
    return true;
  }
  FString Target, Why, Code = TEXT("INVALID_ARGUMENT");
  UBlueprint *Blueprint = TwinBlueprint(Context, Target);
  if (!Blueprint) {
    return true;
  }
  const FString TwinName = GetJsonStringField(LocalPayload, TEXT("actorName"), TEXT(""));
  if (!bCompile) {
    AActor *Twin = PlacedTwin(*World, Blueprint->GeneratedClass, TwinName);
    if (!Twin && !TwinName.IsEmpty()) {
      Bridge.SendAutomationError(RequestingSocket, RequestId, FString::Printf(TEXT("No %s named %s in the level"), *Blueprint->GetName(), *TwinName), TEXT("ACTOR_NOT_FOUND"));
      return true;
    }
    const TSharedPtr<FJsonObject> Audit = McpTwin::Audit(*World, *Blueprint, Twin, Why, Code);
    Bridge.SendAutomationResponse(RequestingSocket, RequestId, Audit.IsValid(),
                                  Audit ? FString::Printf(TEXT("Digital twin audited: %s"), *GetJsonStringField(Audit, TEXT("verdict"))) : Why, Audit, Audit ? FString() : Code);
    return true;
  }
  const TArray<TSharedPtr<FJsonValue>> *Entries = nullptr;
  TArray<McpTwin::FBinding> Bindings;
  TArray<McpTwin::FResolved> Resolved;
  if (!LocalPayload->TryGetArrayField(TEXT("bindings"), Entries) || Entries->Num() == 0 || Entries->Num() > 64) {
    Bridge.SendAutomationError(RequestingSocket, RequestId, TEXT("bindings: 1 to 64 entries, each {topic, target, function or property}"), Code);
    return true;
  }
  for (int32 I = 0; I < Entries->Num(); ++I) {
    const TSharedPtr<FJsonObject> Entry = (*Entries)[I].IsValid() ? (*Entries)[I]->AsObject() : nullptr;
    McpTwin::FBinding &B = Bindings.AddDefaulted_GetRef();
    const bool bRead = Entry && McpTwin::ReadBinding(Entry, B, Why);
    if (!bRead || !McpTwin::Resolve(*World, B, Resolved.AddDefaulted_GetRef(), Why)) {
      Bridge.SendAutomationError(RequestingSocket, RequestId, FString::Printf(TEXT("bindings[%d]: %s"), I, *Why),
                                 bRead && Why.StartsWith(TEXT("No actor")) ? TEXT("ACTOR_NOT_FOUND") : TEXT("INVALID_ARGUMENT"));
      return true;
    }
  }
  // A name another kind of actor answers to is refused before anything is written: the twin placed under it made two.
  if (const AActor *Taken = McpActorAnsweringTo(World, TwinName); Taken && !(Blueprint->GeneratedClass && Taken->IsA(Blueprint->GeneratedClass))) {
    Bridge.SendAutomationError(RequestingSocket, RequestId, McpActorNameTakenMessage(TwinName, *Taken), TEXT("ACTOR_NAME_TAKEN"));
    return true;
  }
  McpTwin::FBroker Broker;
  Broker.Host = GetJsonStringField(LocalPayload, TEXT("host"), Broker.Host);
  Broker.Port = FMath::Clamp(GetJsonIntField(LocalPayload, TEXT("port"), Broker.Port), 1, 65535);
  Broker.Username = GetJsonStringField(LocalPayload, TEXT("username"), TEXT(""));
  const McpBlueprintBehaviour::FAuthorResult Result = McpBlueprintBehaviour::Author(Bridge, RequestId, RequestingSocket, Target, McpTwin::Recipe(Bindings, Resolved, Broker));
  if (!Result.bApplied) {
    Bridge.SendAutomationResponse(RequestingSocket, RequestId, false, Result.Message, Result.Report, Result.ErrorCode);
    return true;
  }
  // Placed, its targets set, and every scene component it drives made movable: a static one never changes in game.
  TArray<UObject *> Touched;
  for (const McpTwin::FResolved &R : Resolved) {
    Touched.AddUnique(R.Object);
  }
  const FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Place Digital Twin")), EMcpMutationDurability::EditorStateOnly, Touched);
  AActor *Twin = PlacedTwin(*World, Blueprint->GeneratedClass, TwinName);
  if (!Twin) {
    const FString Label = TwinName.IsEmpty() ? Blueprint->GetName() : TwinName;
    Twin = SpawnActorInActiveWorld<AActor>(Blueprint->GeneratedClass, ExtractVectorField(LocalPayload, TEXT("location"), FVector::ZeroVector), FRotator::ZeroRotator, Label);
  }
  TArray<TSharedPtr<FJsonValue>> Movable;
  if (Twin) {
    Twin->Modify();
    for (int32 I = 0; I < Bindings.Num(); ++I) {
      if (FObjectProperty *Slot = CastField<FObjectProperty>(Twin->GetClass()->FindPropertyByName(*FString::Printf(TEXT("Target%d"), I)))) {
        Slot->SetObjectPropertyValue_InContainer(Twin, Resolved[I].Object);
      }
      USceneComponent *Scene = Cast<USceneComponent>(Resolved[I].Object);
      if (Scene && Scene->Mobility == EComponentMobility::Static) {
        Scene->Modify();
        Scene->SetMobility(EComponentMobility::Movable);
        Movable.Add(MakeShared<FJsonValueString>(Scene->GetOwner()->GetActorLabel() + TEXT(".") + Scene->GetName()));
      }
    }
    Twin->MarkPackageDirty();
  }
  const TSharedPtr<FJsonObject> Report = Result.Report;
  for (const TCHAR *Field : {TEXT("results"), TEXT("nodeIds"), TEXT("stepCount"), TEXT("succeeded")}) {
    Report->RemoveField(Field);
  }
  Report->SetStringField(TEXT("twin"), Twin ? Twin->GetActorLabel() : FString());
  Report->SetArrayField(TEXT("madeMovable"), Movable);
  Transaction.DescribeInto(Report);
  const TSharedPtr<FJsonObject> Proof = McpTwin::Audit(*World, *Blueprint, Twin, Why, Code);
  const FString Verdict = Proof ? GetJsonStringField(Proof, TEXT("verdict")) : TEXT("inconclusive");
  Report->SetStringField(TEXT("verdict"), Verdict);
  if (Proof) {
    Report->SetObjectField(TEXT("proof"), Proof);
  }
  Bridge.SendAutomationResponse(RequestingSocket, RequestId, true,
                                FString::Printf(TEXT("Digital twin written: %d binding(s) from %s:%d; proof %s. Set BrokerPassword on the placed twin if the broker needs one."),
                                                Bindings.Num(), *Broker.Host, Broker.Port, *Verdict), Report, FString());
  return true;
}
} // namespace McpBlueprintHandlers
