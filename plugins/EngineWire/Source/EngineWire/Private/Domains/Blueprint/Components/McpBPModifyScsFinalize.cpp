#include "Domains/Blueprint/McpBPActionContext.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetSaveRegistry.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPCompileHelpers.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPDiag.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

#include "Domains/SCS/McpSCSHandlers.h"
#include "Domains/SCS/McpSCSPropagate.h"
#include "Domains/ControlActor/Placement/McpPartPlacement.h"
#include "Domains/SCS/McpSCSSupport.h"
#include "Engine/Blueprint.h"

namespace McpBlueprintHandlers {
void FinalizeModifyScsResponse(const FBlueprintActionContext &Context,
                               FModifyScsState &State,
                               UBlueprint *LocalBP) {
  MCP_BLUEPRINT_ACTION_LOCALS(Context);
  // A failed operation used to vanish into operations[]: a batch whose six
  // reparents were all rejected still answered success, "Processed 12 SCS
  // operation(s).", and no warnings. Name every failure at the top, and fail
  // outright when nothing in the batch applied.
  int32 Failed = 0;
  for (const TSharedPtr<FJsonValue> &Summary : State.FinalSummaries) {
    const TSharedPtr<FJsonObject> *Op = nullptr;
    bool bSucceeded = true;
    if (!Summary.IsValid() || !Summary->TryGetObject(Op) || !Op ||
        !(*Op)->TryGetBoolField(TEXT("success"), bSucceeded) || bSucceeded) {
      continue;
    }
    ++Failed;
    const FString Reason = GetJsonStringField(*Op, TEXT("warning"));
    State.LocalWarnings.Add(FString::Printf(
        TEXT("operation %d (%s) failed: %s"),
        static_cast<int32>((*Op)->GetNumberField(TEXT("index"))),
        *GetJsonStringField(*Op, TEXT("type")),
        Reason.IsEmpty() ? TEXT("no reason given") : *Reason));
  }
  // A property the template refused is named even when the rest of its
  // operation applied, so a partial prefab is never reported as a clean one.
  for (const TSharedPtr<FJsonValue> &Summary : State.FinalSummaries) {
    const TSharedPtr<FJsonObject> *Op = nullptr;
    const TArray<TSharedPtr<FJsonValue>> *Rejected = nullptr;
    if (!Summary.IsValid() || !Summary->TryGetObject(Op) || !Op ||
        !(*Op)->TryGetArrayField(TEXT("rejectedProperties"), Rejected)) {
      continue;
    }
    for (const TSharedPtr<FJsonValue> &Entry : *Rejected) {
      State.LocalWarnings.Add(FString::Printf(TEXT("operation %d (%s) did not apply %s"),
          static_cast<int32>((*Op)->GetNumberField(TEXT("index"))),
          *GetJsonStringField(*Op, TEXT("componentName")), *Entry->AsString()));
    }
  }
  // An operation's hint (a new mesh on a hidden component) rides at the top as well, and a name that was taken: what comes
  // after goes by the name asked for (an attachTo of the same batch failed), and a script sees no operation's row.
  for (const TSharedPtr<FJsonValue> &Summary : State.FinalSummaries) {
    const TSharedPtr<FJsonObject> *Op = nullptr;
    if (!Summary.IsValid() || !Summary->TryGetObject(Op) || !Op) {
      continue;
    }
    const int32 Index = static_cast<int32>((*Op)->GetNumberField(TEXT("index")));
    FString Hint, Wanted;
    if ((*Op)->TryGetStringField(TEXT("originalName"), Wanted)) {
      State.LocalWarnings.Add(FString::Printf(TEXT("operation %d: this Blueprint has a member named %s already, so the new component is %s"),
          Index, *Wanted, *GetJsonStringField(*Op, TEXT("renamedTo"))));
    }
    if ((*Op)->TryGetStringField(TEXT("hint"), Hint)) {
      State.LocalWarnings.Add(FString::Printf(TEXT("operation %d: %s"), Index, *Hint));
    }
  }
  State.bOk = State.FinalSummaries.Num() > Failed;
  // `compiled` used to echo the REQUEST flag, so a batch that left the
  // blueprint broken still answered compiled:true and the breakage stayed
  // invisible until play. Compile first, report what the compiler said, and do
  // not write a blueprint to disk that just failed to compile.
  bool bCompileOk = false;
  TSharedPtr<FJsonObject> CompileInfo = McpHandlerUtils::CreateResultObject();
  McpSCSHandlers::EnableLoadOverlapsForBuoyancy(LocalBP);
  if (State.bCompile) {
    FString CompileError;
    bCompileOk =
        McpCompileBlueprintWithDiagnostics(LocalBP, CompileInfo, CompileError, 6);
    if (!bCompileOk) {
      State.LocalWarnings.Add(FString::Printf(
          TEXT("Blueprint does NOT compile after these operations: %s"),
          CompileError.IsEmpty() ? TEXT("no compiler message") : *CompileError));
    }
  }
  TArray<FString> RepropagateMissed;
  // A copy that takes its value only now, re-created by the compile, is a step of its own (none when none is written).
  FMcpScsEditStep LateStep(TEXT("Update Placed Components"));
  const int32 Repropagated = McpScsPropagate::RepropagatePending(&RepropagateMissed);
  LateStep.Close();
  // The final say on every placed instance: one still holding the old value
  // after this last push is named, never counted as updated.
  for (const FString &Missed : RepropagateMissed) {
    State.LocalWarnings.Add(FString::Printf(
        TEXT("placed instance kept its old value: %s"), *Missed));
  }
  if (State.bSave && !(State.bCompile && !bCompileOk)) {
    State.bSaveResult = SaveLoadedAssetThrottled(LocalBP);
    if (!State.bSaveResult) {
      State.LocalWarnings.Add(TEXT("Blueprint failed to save during apply; check output log."));
    }
  }
  // A part buried in another part of the same actor answered "Processed 1 SCS operation(s)." with nothing else:
  // both parts belong to one actor, so no placement check saw them. Measure the parts this batch
  // touched against the rest of the actor and say so here.
  TSet<FString> Touched;
  for (const TSharedPtr<FJsonValue> &Summary : State.FinalSummaries) {
    const TSharedPtr<FJsonObject> *Op = nullptr;
    if (Summary.IsValid() && Summary->TryGetObject(Op) && Op && GetJsonBoolField(*Op, TEXT("success"))) {
      Touched.Add(GetJsonStringField(*Op, TEXT("componentName")));
    }
  }
  Touched.Remove(FString());
  TArray<TSharedPtr<FJsonValue>> PartWarnings;
  if (Touched.Num() > 0) {
    const McpPartPlacement::FPartAudit Parts = McpPartPlacement::AuditBlueprintParts(LocalBP, Touched);
    for (int32 Index = 0; Index < Parts.Issues.Num() && Index < 8; ++Index) {
      PartWarnings.Add(MakeShared<FJsonValueObject>(McpPartPlacement::IssueToJson(Parts.Issues[Index])));
      State.LocalWarnings.Add(Parts.Issues[Index].Issue);
    }
    State.LocalWarnings.Append(Parts.Notes);
  }
  TArray<TSharedPtr<FJsonValue>> WarningValues = McpHandlerUtils::ToJsonStringArray(State.LocalWarnings);
  TSharedPtr<FJsonObject> ResultPayload = McpHandlerUtils::CreateResultObject();
  ResultPayload->SetStringField(TEXT("blueprintPath"), State.NormalizedBlueprintPath);
  ResultPayload->SetArrayField(TEXT("operations"), State.FinalSummaries);
  ResultPayload->SetBoolField(TEXT("compiled"), bCompileOk);
  ResultPayload->SetStringField(TEXT("compilerStatus"), McpBlueprintStatusName(LocalBP->Status));
  const TArray<TSharedPtr<FJsonValue>> *ScsDiagnostics = nullptr;
  if (CompileInfo->TryGetArrayField(TEXT("diagnostics"), ScsDiagnostics)) {
    ResultPayload->SetArrayField(TEXT("diagnostics"), *ScsDiagnostics);
  }
  ResultPayload->SetBoolField(TEXT("saved"), State.bSave && State.bSaveResult);
  // The receipt's changes[] reads changedAssets: a batch that applied anything changed the Blueprint.
  if (State.bOk) {
    TArray<TSharedPtr<FJsonValue>> Changed;
    Changed.Add(MakeShared<FJsonValueString>(State.NormalizedBlueprintPath));
    ResultPayload->SetArrayField(TEXT("changedAssets"), Changed);
  }
  if (Repropagated > 0) {
    ResultPayload->SetNumberField(TEXT("instancesRepropagated"), Repropagated);
  }
  if (PartWarnings.Num() > 0) {
    ResultPayload->SetArrayField(TEXT("partWarnings"), PartWarnings);
  }
  if (WarningValues.Num() > 0) {
    ResultPayload->SetArrayField(TEXT("warnings"), WarningValues);
  }
  const FString Message = Failed > 0
      ? FString::Printf(TEXT("Processed %d SCS operation(s); %d failed (see warnings)."),
                        State.FinalSummaries.Num(), Failed)
      : FString::Printf(TEXT("Processed %d SCS operation(s)."), State.FinalSummaries.Num());
  Bridge.SendAutomationResponse(RequestingSocket, RequestId, State.bOk, Message,
      ResultPayload, State.bOk ? FString() : FString(TEXT("SCS_OPERATION_FAILED")));
}
} // namespace McpBlueprintHandlers
