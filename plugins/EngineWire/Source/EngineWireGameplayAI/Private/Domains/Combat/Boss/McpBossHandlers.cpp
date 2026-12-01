// Copyright (c) 2025 EngineWire Contributors
// compile_boss_encounter and audit_boss_encounter (manage_combat): the loops scheduled (or the rules that conflict
// named, with nothing written), the encounter written onto a Pawn Blueprint, then proved by the audit on the class it
// compiled to.
#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "Domains/Combat/Boss/McpBoss.h"
#include "Domains/Combat/McpCombatPrivate.h"

#include "GameFramework/Pawn.h"

namespace McpCombatHandlers {
namespace {
TSharedPtr<FJsonObject> Schedule(const McpBoss::FSpec &Spec, const McpBoss::FPlan &Plan) {
  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
  TArray<TSharedPtr<FJsonValue>> Phases;
  for (int32 P = 0; P < Spec.Phases.Num(); ++P) {
    const McpBoss::FPhase &Phase = Spec.Phases[P];
    const TSharedPtr<FJsonObject> Each = MakeShared<FJsonObject>();
    Each->SetStringField(TEXT("name"), Phase.Name);
    Each->SetNumberField(TEXT("below"), Phase.Below);
    Each->SetNumberField(TEXT("transitionSeconds"), McpBoss::SecondsOf(Phase.Transition));
    Each->SetNumberField(TEXT("loopSeconds"), McpBoss::SecondsOf(Spec.LoopSteps(P)));
    TArray<TSharedPtr<FJsonValue>> Loop;
    for (const McpBoss::FSlot &Slot : Phase.Loop) {
      const TSharedPtr<FJsonObject> S = MakeShared<FJsonObject>();
      S->SetStringField(TEXT("attack"), Spec.Attacks[Slot.Attack].Name);
      S->SetNumberField(TEXT("idleSeconds"), McpBoss::SecondsOf(Slot.Idle));
      Loop.Add(MakeShared<FJsonValueObject>(S));
    }
    Each->SetArrayField(TEXT("loop"), Loop);
    Phases.Add(MakeShared<FJsonValueObject>(Each));
  }
  Out->SetArrayField(TEXT("phases"), Phases);
  Out->SetNumberField(TEXT("idleSeconds"), McpBoss::SecondsOf(Plan.Idle));
  Out->SetBoolField(TEXT("optimal"), Plan.bOptimal);
  Out->SetNumberField(TEXT("solveSeconds"), Plan.Seconds);
  return Out;
}
} // namespace

bool FCombatActionContext::HandleBossEncounter() const {
  const bool bCompile = SubAction == TEXT("compile_boss_encounter");
  if (!bCompile && SubAction != TEXT("audit_boss_encounter")) {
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
    const TSharedPtr<FJsonObject> Audit = McpBoss::Audit(*World, *Blueprint, Payload, Why, Code);
    SendAutomationResponse(RequestingSocket, RequestId, Audit.IsValid(),
                           Audit ? FString::Printf(TEXT("Boss encounter audited: %s"), *GetJsonStringField(Audit, TEXT("verdict"))) : Why, Audit, Audit ? FString() : Code);
    return true;
  }
  if (!Blueprint->ParentClass || !Blueprint->ParentClass->IsChildOf(APawn::StaticClass())) {
    SendAutomationError(RequestingSocket, RequestId, TEXT("A boss is a Pawn: blueprintPath must name a Pawn or Character Blueprint"), TEXT("NOT_A_PAWN_BLUEPRINT"));
    return true;
  }
  McpBoss::FSpec Spec;
  if (!McpBoss::ReadSpec(Payload, Spec, Why)) {
    SendAutomationError(RequestingSocket, RequestId, Why, TEXT("INVALID_ARGUMENT"));
    return true;
  }
  const McpBoss::FPlan Plan = McpBoss::Plan(Spec, FMath::Clamp(GetJsonNumberField(Payload, TEXT("budgetMs"), 10000.0), 100.0, 120000.0) / 1000.0);
  if (Plan.Outcome == McpBoss::EPlan::Impossible) {
    // The answer is the proof: no loop keeps these rules together, and nothing was written.
    const TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
    Result->SetStringField(TEXT("outcome"), TEXT("impossible"));
    TArray<TSharedPtr<FJsonValue>> Conflict;
    for (const FString &Rule : Plan.Conflict) {
      Conflict.Add(MakeShared<FJsonValueString>(Rule));
    }
    Result->SetArrayField(TEXT("conflict"), Conflict);
    Result->SetBoolField(TEXT("minimal"), Plan.bMinimal);
    Result->SetStringField(TEXT("why"), Plan.Why);
    SendAutomationResponse(RequestingSocket, RequestId, true, FString::Printf(TEXT("Impossible encounter: %s. Nothing was written."), *Plan.Why), Result);
    return true;
  }
  if (Plan.Outcome != McpBoss::EPlan::Solved) {
    SendAutomationError(RequestingSocket, RequestId,
                        Plan.Outcome == McpBoss::EPlan::Timeout ? TEXT("No schedule found within the budget, and none proved impossible: give a larger budgetMs") : Plan.Why,
                        Plan.Outcome == McpBoss::EPlan::Timeout ? TEXT("TIMEOUT") : TEXT("SCHEDULE_FAILED"));
    return true;
  }
  const McpBlueprintBehaviour::FSnapshot Before = McpBlueprintBehaviour::TakeSnapshot(Blueprint);
  const McpBlueprintBehaviour::FAuthorResult R = McpBlueprintBehaviour::Author(Bridge, RequestId, RequestingSocket, Blueprint->GetPathName(), McpBoss::Recipe(Spec), &Before);
  if (!R.bApplied) {
    SendAutomationResponse(RequestingSocket, RequestId, false, R.Message, R.Report, R.ErrorCode);
    return true;
  }
  const TSharedPtr<FJsonObject> Report = R.Report;
  for (const TCHAR *Field : {TEXT("results"), TEXT("nodeIds"), TEXT("stepCount"), TEXT("succeeded")}) {
    Report->RemoveField(Field);
  }
  Report->SetStringField(TEXT("outcome"), TEXT("written"));
  Report->SetObjectField(TEXT("schedule"), Schedule(Spec, Plan));
  const TSharedPtr<FJsonObject> Proof = McpBoss::Audit(*World, *Blueprint, Payload, Why, Code);
  const FString Verdict = Proof ? GetJsonStringField(Proof, TEXT("verdict")) : TEXT("inconclusive");
  Report->SetStringField(TEXT("verdict"), Verdict);
  if (Proof) {
    Report->SetObjectField(TEXT("proof"), Proof);
  }
  SendAutomationResponse(RequestingSocket, RequestId, true,
                         FString::Printf(TEXT("Boss encounter written: %s has %g health in %d phases, %d attacks scheduled with %.1f s idle%s; proof %s."), *Blueprint->GetName(),
                                         Spec.MaxHealth, Spec.Phases.Num(), Spec.Attacks.Num(), McpBoss::SecondsOf(Plan.Idle), Plan.bOptimal ? TEXT(" (least possible)") : TEXT(""), *Verdict),
                         Report);
  return true;
}
} // namespace McpCombatHandlers
