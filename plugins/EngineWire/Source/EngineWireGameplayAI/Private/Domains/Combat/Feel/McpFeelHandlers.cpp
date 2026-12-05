// Copyright (c) 2025 EngineWire Contributors
// compile_combat_feel and audit_combat_feel (manage_combat): a melee moveset written onto a Character Blueprint, with a
// binding per input, then proved by the audit on the class it compiled to.
#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "Domains/Combat/Feel/McpFeel.h"
#include "Domains/Combat/McpCombatPrivate.h"
#include "Domains/Play/Tests/McpPlayTests.h"

#include "Camera/CameraComponent.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "GameFramework/Character.h"

namespace McpCombatHandlers {
namespace {
// The camera the shake turns: the one named, else the Blueprint's first camera component variable (its own or a
// parent's), else none.
FString CameraOf(UBlueprint &Blueprint, const FString &Named, FString &OutWhy) {
  UClass *Class = Blueprint.GeneratedClass;
  for (UBlueprint *Each = &Blueprint; Each; Each = Each->ParentClass ? Cast<UBlueprint>(Each->ParentClass->ClassGeneratedBy) : nullptr) {
    for (USCS_Node *Node : Each->SimpleConstructionScript ? Each->SimpleConstructionScript->GetAllNodes() : TArray<USCS_Node *>()) {
      const FString Name = Node ? Node->GetVariableName().ToString() : FString();
      if (Node && Cast<UCameraComponent>(Node->ComponentTemplate) && (Named.IsEmpty() || Name == Named)) {
        return Name;
      }
    }
  }
  for (TFieldIterator<FObjectProperty> It(Class); It; ++It) {
    if (It->PropertyClass && It->PropertyClass->IsChildOf(UCameraComponent::StaticClass()) && It->HasAnyPropertyFlags(CPF_BlueprintVisible) &&
        (Named.IsEmpty() || It->GetName() == Named)) {
      return It->GetName();
    }
  }
  OutWhy = Named.IsEmpty() ? FString() : FString::Printf(TEXT("%s has no camera component named %s"), *Blueprint.GetName(), *Named);
  return FString();
}
} // namespace

bool FCombatActionContext::HandleCombatFeel() const {
  const bool bCompile = SubAction == TEXT("compile_combat_feel");
  if (!bCompile && SubAction != TEXT("audit_combat_feel")) {
    return false;
  }
  UWorld *World = McpHandlerUtils::GetEditorWorld();
  UBlueprint *Blueprint = World ? LoadBlueprintOrReply() : nullptr;
  if (!World || !Blueprint) {
    if (!World) {
      SendAutomationError(RequestingSocket, RequestId, TEXT("No editor world"), TEXT("EDITOR_NOT_READY"));
    }
    return true;
  }
  FString Why, Code;
  if (!bCompile) {
    const TSharedPtr<FJsonObject> Audit = McpFeel::Audit(*World, *Blueprint, Payload, Why, Code);
    SendAutomationResponse(RequestingSocket, RequestId, Audit.IsValid(),
                           Audit ? FString::Printf(TEXT("Combat feel audited: %s"), *GetJsonStringField(Audit, TEXT("verdict"))) : Why, Audit, Audit ? FString() : Code);
    return true;
  }
  if (!Blueprint->ParentClass || !Blueprint->ParentClass->IsChildOf(ACharacter::StaticClass())) {
    SendAutomationError(RequestingSocket, RequestId, TEXT("A combat feel is written onto a Character Blueprint"), TEXT("NOT_A_CHARACTER_BLUEPRINT"));
    return true;
  }
  McpFeel::FSpec Spec;
  if (!McpFeel::ReadSpec(Payload, Spec, Why)) {
    SendAutomationError(RequestingSocket, RequestId, Why, TEXT("INVALID_ARGUMENT"));
    return true;
  }
  const FString TargetPath = GetJsonStringField(Payload, TEXT("targetClass"), Spec.TargetClass);
  UClass *Target = LoadObject<UClass>(nullptr, *TargetPath);
  Target = Target ? Target : LoadObject<UClass>(nullptr, *(TargetPath + TEXT("_C")));
  if (!Target || !Target->IsChildOf(APawn::StaticClass())) {
    SendAutomationError(RequestingSocket, RequestId, FString::Printf(TEXT("targetClass %s is no Pawn class"), *TargetPath), TEXT("INVALID_ARGUMENT"));
    return true;
  }
  Spec.TargetClass = Target->GetPathName();
  Spec.TeamVariable = GetJsonStringField(Payload, TEXT("teamVariable"));
  const FProperty *Team = nullptr;
  if (!Spec.TeamVariable.IsEmpty()) {
    // The pawn's own variable; the class that declares it is the side's kind, whose members are compared.
    for (UClass *Own : {Blueprint->GeneratedClass.Get(), Blueprint->SkeletonGeneratedClass.Get()}) {
      Team = Own && !Team ? Own->FindPropertyByName(*Spec.TeamVariable) : Team;
    }
    UClass *Side = Team ? Team->GetOwnerClass() : nullptr;
    const UBlueprint *Declares = Side ? Cast<UBlueprint>(Side->ClassGeneratedBy) : nullptr;
    Side = Declares && Declares->GeneratedClass ? Declares->GeneratedClass.Get() : Side;
    Team = Side ? McpFeel::TeamProperty(*Side, Spec.TeamVariable, Why) : nullptr;
    if (!Team) {
      SendAutomationError(RequestingSocket, RequestId,
                          Why.IsEmpty() ? FString::Printf(TEXT("%s has no compiled variable named %s"), *Blueprint->GetName(), *Spec.TeamVariable) : Why,
                          TEXT("INVALID_ARGUMENT"));
      return true;
    }
    Spec.TeamClass = Side->GetPathName();
  }
  const FString Camera = CameraOf(*Blueprint, GetJsonStringField(Payload, TEXT("camera")), Why);
  if (!Why.IsEmpty()) {
    SendAutomationError(RequestingSocket, RequestId, Why, TEXT("COMPONENT_NOT_FOUND"));
    return true;
  }
  // One snapshot for the moveset and every input, so a failure in any leaves the Blueprint as it was.
  const McpBlueprintBehaviour::FSnapshot Before = McpBlueprintBehaviour::TakeSnapshot(Blueprint);
  TSharedPtr<FJsonObject> Report;
  for (int32 Part = -1; Part < Spec.Keys.Num(); ++Part) {
    const TSharedPtr<FJsonObject> Recipe = Part < 0 ? McpFeel::Recipe(Spec, Camera, Team) : McpFeel::InputRecipe(Part, Spec.Keys[Part]);
    const McpBlueprintBehaviour::FAuthorResult Result = McpBlueprintBehaviour::Author(Bridge, RequestId, RequestingSocket, Blueprint->GetPathName(), Recipe, &Before);
    if (!Result.bApplied) {
      SendAutomationResponse(RequestingSocket, RequestId, false, Result.Message, Result.Report, Result.ErrorCode);
      return true;
    }
    Report = Report ? Report : Result.Report;
  }
  for (const TCHAR *Field : {TEXT("results"), TEXT("nodeIds"), TEXT("stepCount"), TEXT("succeeded")}) {
    Report->RemoveField(Field);
  }
  Report->SetStringField(TEXT("camera"), Camera);
  const TSharedPtr<FJsonObject> Proof = McpFeel::Audit(*World, *Blueprint, Payload, Why, Code);
  const FString Verdict = Proof ? GetJsonStringField(Proof, TEXT("verdict")) : TEXT("inconclusive");
  Report->SetStringField(TEXT("verdict"), Verdict);
  if (Proof) {
    Report->SetObjectField(TEXT("proof"), Proof);
  }
  TArray<McpPlayTests::FPress> Presses;
  const TArray<FString> Facts = Blueprint->GeneratedClass ? McpFeel::PlayFacts(*World, *Blueprint->GeneratedClass.Get(), Presses) : TArray<FString>();
  McpPlayTests::KeepCompiledInto(*Report, Payload, TEXT("manage_combat.compile_combat_feel"), Facts, 4.0, {}, Presses);
  SendAutomationResponse(RequestingSocket, RequestId, true,
                         FString::Printf(TEXT("Combat feel written: %d move(s) on %d input(s)%s; proof %s."), Spec.Moves.Num(), Spec.Keys.Num(),
                                         Camera.IsEmpty() ? TEXT(", no camera to shake") : *FString::Printf(TEXT(", shaking %s"), *Camera), *Verdict),
                         Report);
  return true;
}
} // namespace McpCombatHandlers
