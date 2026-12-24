#include "Domains/Blueprint/McpBPActionContext.h"
#include "Domains/Blueprint/McpHoldCompiles.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPCompileHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "HAL/PlatformTime.h"

#include "Domains/SCS/McpSCSHandlers.h"
#include "Domains/SCS/McpSCSPropagate.h"
#include "Foundation/BridgeHelpers/Blueprints/McpPropCdoComponents.h"
#include "Foundation/McpCapabilityAuthorization.h"
#include "Engine/Blueprint.h"
#include "Engine/SimpleConstructionScript.h"

namespace McpBlueprintHandlers {
bool HandleBlueprintModifyScs(const FBlueprintActionContext &Context) {
  MCP_BLUEPRINT_ACTION_LOCALS(Context);
  if (!(ActionMatchesPattern(TEXT("modify_scs")))) {
    return false;
  }

  const double HandlerStartTimeSec = FPlatformTime::Seconds();
  UE_LOG(LogEngineWireSubsystem, Verbose,
         TEXT("blueprint_modify_scs handler start (RequestId=%s)"), *RequestId);
  FModifyScsState State;
  if (!PrepareModifyScsPayload(Context, State) ||
      !ResolveModifyScsTarget(Context, State) ||
      !RequireModifyScsOperations(Context, State) ||
      !ValidateModifyScsOperations(Context, State)) {
    return true;
  }

  UBlueprint *LocalBP = nullptr;
  USimpleConstructionScript *LocalSCS = nullptr;
  if (!LoadModifyScsBlueprint(Context, State, LocalBP, LocalSCS)) {
    return true;
  }

  // An edit to a component's values goes on to the placed copies that follow it, and a value set on a component the
  // batch adds goes to every placed copy: refused before anything changes when one of those copies lies outside the
  // caller's paths. Adding, attaching and reparenting change only the class, which every copy takes as it is rebuilt.
  if (ModifyScsReachesOutside(LocalBP, LocalSCS, State.DeferredOps)) {
    Bridge.SendAutomationError(RequestingSocket, RequestId, McpPropertyCdoComponents::OutsidePlacedCopiesRefusal,
                               McpAuthorizationCodes::PathNotPermitted);
    return true;
  }
  // The batch's undo step: without one a batch left only the steps the engine's own add and rename make, so undo
  // took a node back and left every value, attachment and placed copy the batch had changed.
  FMcpScsBatchStep::Begin(LocalBP);
  LocalBP->Modify();
  LocalSCS->Modify();
  McpScsPropagate::Pending().Reset();
  // Components added one after the other are compiled once, with the last of them (FMcpHoldCompiles), and those the batch
  // ends with by its own compile below: the last one's values were a second undo step after a compile of their own.
  const auto Adds = [&State](int32 At) {
    return State.DeferredOps.IsValidIndex(At) &&
           GetJsonStringField(State.DeferredOps[At]->AsObject(), TEXT("type")).Equals(TEXT("add_component"), ESearchCase::IgnoreCase);
  };
  FString Waiting; // the last component added whose compile was held
  for (int32 Index = 0; Index < State.DeferredOps.Num(); ++Index) {
    // Every entry is an object with a type: ValidateModifyScsOperations refused the batch otherwise.
    const TSharedPtr<FJsonObject> Op = State.DeferredOps[Index]->AsObject();
    FString OpType;
    Op->TryGetStringField(TEXT("type"), OpType);
    const FString NormalizedType = OpType.ToLower();
    TSharedPtr<FJsonObject> OpSummary = McpHandlerUtils::CreateResultObject();
    OpSummary->SetNumberField(TEXT("index"), Index);
    OpSummary->SetStringField(TEXT("type"), NormalizedType);
    // An op's durationMs (milliseconds per edit) was log detail in every reply; the handler's time stays in the log.
    LocalSCS = LocalBP->SimpleConstructionScript ? LocalBP->SimpleConstructionScript.Get() : LocalSCS; // a compile can replace it
    const bool bCompiledAtTheEnd = State.bCompile && Index + 1 == State.DeferredOps.Num();
    const FMcpHoldCompiles Hold(Adds(Index) && (Adds(Index + 1) || bCompiledAtTheEnd));
    ApplyModifyScsOperation(LocalBP, LocalSCS, NormalizedType, Op, OpSummary);
    State.FinalSummaries.Add(MakeShared<FJsonValueObject>(OpSummary));
    if (Hold.Held) {
      const FString Added = GetJsonStringField(OpSummary, OpSummary->HasField(TEXT("renamedTo")) ? TEXT("renamedTo") : TEXT("componentName"));
      Waiting = GetJsonBoolField(OpSummary, TEXT("success")) ? Added : Waiting;
    } else if (!Waiting.IsEmpty()) {
      // The last of them was there already, or could not be made, and compiled nothing.
      if (!LocalBP->GeneratedClass || !LocalBP->GeneratedClass->FindPropertyByName(FName(*Waiting))) {
        FMcpScsBatchStep::End();
        McpSafeCompileBlueprint(LocalBP);
        FMcpScsBatchStep::Begin(LocalBP);
      }
      Waiting.Reset();
    }
  }

  // Ended before the compile below, which must not run inside a step.
  FMcpScsBatchStep::End();
  FinalizeModifyScsResponse(Context, State, LocalBP);
  UE_LOG(LogEngineWireSubsystem, Verbose,
         TEXT("blueprint_modify_scs completed in %.2f ms"),
         (FPlatformTime::Seconds() - HandlerStartTimeSec) * 1000.0);
  return true;
}
} // namespace McpBlueprintHandlers
