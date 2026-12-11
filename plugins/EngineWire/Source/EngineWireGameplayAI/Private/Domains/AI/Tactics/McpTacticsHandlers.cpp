// Copyright (c) 2025 EngineWire Contributors
// compile_squad_tactics and audit_squad_tactics (manage_ai): the squad's assets written beside a Pawn Blueprint, its
// contexts' and BeginPlay's graphs authored, the soldier set to be possessed by an AI controller, and the result proved
// by the audit when a scenario (squad, threat) is given.
#include "Domains/AI/Tactics/McpTactics.h"
#include "Core/Routing/McpConsolidatedActionRouting.h"
#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "Domains/Play/Tests/McpPlayTests.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPAssetLoad.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Safety/McpSafeOperationsAssetSave.h"

#include "AIController.h"
#include "BehaviorTree/BehaviorTree.h"
#include "BehaviorTree/BlackboardData.h"
#include "Engine/Blueprint.h"
#include "EnvironmentQuery/EnvQuery.h"
#include "EnvironmentQuery/EnvQueryManager.h"
#include "GameFramework/Pawn.h"

namespace McpTactics {
bool HandleSquadTactics(UEngineWireSubsystem *Bridge, const FString &RequestId, const TSharedPtr<FJsonObject> &Payload, TSharedPtr<FMcpBridgeWebSocket> Socket) {
  const bool bCompile = McpConsolidatedActions::GetPayloadSubAction(Payload) == TEXT("compile_squad_tactics");
  const auto Fail = [&](const FString &Why, const FString &Code) {
    Bridge->SendAutomationError(Socket, RequestId, Why, Code);
    return true;
  };
  UWorld *World = McpHandlerUtils::GetEditorWorld();
  if (!World) {
    return Fail(TEXT("No editor world"), TEXT("EDITOR_NOT_READY"));
  }
  FString Normalized, Why, Code;
  UBlueprint *Soldier = LoadBlueprintAsset(GetJsonStringField(Payload, TEXT("blueprintPath")), Normalized, Why);
  if (!Soldier) {
    return Fail(Why.IsEmpty() ? TEXT("blueprintPath must name the soldier's Blueprint") : Why, TEXT("BLUEPRINT_NOT_FOUND"));
  }
  if (!Soldier->ParentClass || !Soldier->ParentClass->IsChildOf(APawn::StaticClass())) {
    return Fail(TEXT("Squad tactics drive a Pawn: blueprintPath must name a Pawn or Character Blueprint"), TEXT("NOT_A_PAWN_BLUEPRINT"));
  }
  // The contexts' recipes and the proof read the soldier's class: a Blueprint that has never compiled has none.
  if (!Soldier->GeneratedClass) {
    return Fail(FString::Printf(TEXT("%s has never compiled, so it has no class to drive: compile it first"), *Soldier->GetName()), TEXT("NOT_COMPILED"));
  }
  const bool bScenario = Payload->HasField(TEXT("squad")) || Payload->HasField(TEXT("threat"));
  int32 PlanStates = 0, FireFrames = 0;
  if (!ReadProofCounts(Payload, PlanStates, FireFrames, Why)) {
    return Fail(Why, TEXT("INVALID_ARGUMENT")); // before anything is written
  }
  if (!bCompile) {
    const TSharedPtr<FJsonObject> Audit = McpTactics::Audit(*World, *Soldier, Payload, Why, Code);
    Bridge->SendAutomationResponse(Socket, RequestId, Audit.IsValid(),
                                   Audit ? FString::Printf(TEXT("Squad tactics audited: %s"), *GetJsonStringField(Audit, TEXT("verdict"))) : Why, Audit, Audit ? FString() : Code);
    return true;
  }
  FSpec Spec;
  FAssets A;
  if (!ReadSpec(Payload, Spec, Why)) {
    return Fail(Why, TEXT("INVALID_ARGUMENT"));
  }
  if (!Assets(*Soldier, true, A, Why, Code)) {
    return Fail(Why, Code);
  }
  TSharedPtr<FJsonObject> Report;
  // The contexts first (the query names their classes); their recipes hold nothing of this call, so writing them again
  // leaves them as every compile does. Then the soldier, which names the tree by path only, and only once it is
  // authored the Blackboard, query and tree, which carry this call's spec: a soldier that fails leaves them as they were.
  for (UBlueprint *Context : {A.Threat, A.Claims}) {
    const McpBlueprintBehaviour::FAuthorResult R =
        McpBlueprintBehaviour::Author(*Bridge, RequestId, Socket, Context->GetPathName(), Context == A.Threat ? ThreatRecipe() : ClaimsRecipe());
    if (!R.bApplied) {
      Bridge->SendAutomationResponse(Socket, RequestId, false, R.Message, R.Report, R.ErrorCode);
      return true;
    }
    if (!Context->GeneratedClass) {
      return Fail(FString::Printf(TEXT("%s was written but did not compile, so the query has no class to name"), *Context->GetName()), TEXT("NOT_COMPILED"));
    }
  }
  const McpBlueprintBehaviour::FSnapshot Before = McpBlueprintBehaviour::TakeSnapshot(Soldier);
  const McpBlueprintBehaviour::FAuthorResult R = McpBlueprintBehaviour::Author(*Bridge, RequestId, Socket, Soldier->GetPathName(), SoldierRecipe(*A.Tree, *A.Query, *Soldier->GeneratedClass.Get(), Spec), &Before);
  if (!R.bApplied) {
    Bridge->SendAutomationResponse(Socket, RequestId, false, R.Message, R.Report, R.ErrorCode);
    return true;
  }
  WriteBlackboard(*A.Blackboard);
  WriteQuery(*A.Query, Spec, *A.Threat->GeneratedClass.Get(), *A.Claims->GeneratedClass.Get());
  WriteQuery(*A.Advance, AdvanceSpec(Spec), *A.Threat->GeneratedClass.Get(), *A.Claims->GeneratedClass.Get());
#if USE_EQS_DEBUGGER
  UEnvQueryManager::NotifyAssetUpdate(A.Query); // a world's cached instance of the old query would run on
  UEnvQueryManager::NotifyAssetUpdate(A.Advance);
#endif
  WriteTree(*A.Tree, *A.Blackboard, *A.Advance, Spec);
  for (UObject *Asset : TArray<UObject *>{A.Blackboard, A.Query, A.Advance, A.Tree}) {
    if (!McpSafeOperations::McpSafeAssetSave(Asset)) {
      return Fail(FString::Printf(TEXT("%s was written but could not be saved: the soldier's tactics are changed in the editor, not on disk"), *Asset->GetPathName()), TEXT("SAVE_FAILED"));
    }
  }
  // Placed or spawned, an AI controller possesses the soldier and its BeginPlay runs the tree.
  if (APawn *Defaults = Cast<APawn>(Soldier->GeneratedClass->GetDefaultObject())) {
    Defaults->Modify();
    Defaults->AutoPossessAI = EAutoPossessAI::PlacedInWorldOrSpawned;
    Defaults->AIControllerClass = Defaults->AIControllerClass ? Defaults->AIControllerClass : TSubclassOf<AController>(AAIController::StaticClass());
    Soldier->MarkPackageDirty();
    if (!McpSafeOperations::McpSafeAssetSave(Soldier)) {
      return Fail(FString::Printf(TEXT("%s was written but could not be saved: the soldier's tactics are changed in the editor, not on disk"), *Soldier->GetPathName()), TEXT("SAVE_FAILED"));
    }
  }
  Report = R.Report;
  for (const TCHAR *Field : {TEXT("results"), TEXT("nodeIds"), TEXT("stepCount"), TEXT("succeeded")}) {
    Report->RemoveField(Field);
  }
  TArray<TSharedPtr<FJsonValue>> Created;
  for (const FString &Each : A.Created) {
    Created.Add(MakeShared<FJsonValueString>(Each));
  }
  Report->SetArrayField(TEXT("createdAssets"), Created);
  Report->SetStringField(TEXT("behaviorTree"), A.Tree->GetPathName());
  Report->SetStringField(TEXT("query"), A.Query->GetPathName());
  Report->SetStringField(TEXT("advanceQuery"), A.Advance->GetPathName());
  Report->SetStringField(TEXT("blackboard"), A.Blackboard->GetPathName());
  FString Verdict = TEXT("unproved");
  if (bScenario) {
    const TSharedPtr<FJsonObject> Proof = McpTactics::Audit(*World, *Soldier, Payload, Why, Code);
    if (!Proof) {
      return Fail(FString::Printf(TEXT("Squad tactics written, but the scenario could not be staged: %s"), *Why), Code);
    }
    Verdict = GetJsonStringField(Proof, TEXT("verdict"));
    Report->SetObjectField(TEXT("proof"), Proof);
  }
  Report->SetStringField(TEXT("verdict"), Verdict);
  McpPlayTests::KeepCompiledInto(*Report, Payload, TEXT("manage_ai.compile_squad_tactics"), PlayFacts(*World, *Soldier->GeneratedClass.Get(), Spec), 10.0);
  Bridge->SendAutomationResponse(Socket, RequestId, true,
                                 FString::Printf(TEXT("Squad tactics written: %s runs %s for cover; proof %s."), *Soldier->GetName(), *A.Tree->GetName(), *Verdict), Report);
  return true;
}
} // namespace McpTactics
