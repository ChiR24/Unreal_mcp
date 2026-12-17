#include "Domains/Blueprint/McpBPActionContext.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "HAL/PlatformTime.h"

#include "Domains/Blueprint/Components/McpBPScsOpFields.h"
#include "Domains/Blueprint/Components/McpBPScsTransform.h"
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

  // An edit to a component's values goes on to the placed copies that follow it. A batch's followers cannot all be read
  // before its first edit lands, so it is refused before anything changes when a placed copy lies outside the caller's
  // paths; adding and attaching change only the class, which every copy takes as it is rebuilt.
  const bool bEditsValues = State.DeferredOps.ContainsByPredicate([](const TSharedPtr<FJsonValue> &Each) {
    FString Type;
    Each->AsObject()->TryGetStringField(TEXT("type"), Type);
    const TSharedPtr<FJsonObject> Op = MakeShared<FJsonObject>(*Each->AsObject());
    McpScsTransform::FoldDirect(Op); // a location given on the operation itself is an edit too
    return Type.Equals(TEXT("modify_component"), ESearchCase::IgnoreCase) ||
           (Type.Equals(TEXT("add_component"), ESearchCase::IgnoreCase) && ScsOpHasEdits(Op));
  });
  if (bEditsValues && McpPropertyCdoComponents::PlacedOutsideCaller(LocalBP)) {
    Bridge.SendAutomationError(RequestingSocket, RequestId, McpPropertyCdoComponents::OutsideCopiesRefusal,
                               McpAuthorizationCodes::PathNotPermitted);
    return true;
  }
  LocalBP->Modify();
  LocalSCS->Modify();
  McpScsPropagate::Pending().Reset();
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
    ApplyModifyScsOperation(LocalBP, LocalSCS, NormalizedType, Op, OpSummary);
    State.FinalSummaries.Add(MakeShared<FJsonValueObject>(OpSummary));
  }

  FinalizeModifyScsResponse(Context, State, LocalBP);
  UE_LOG(LogEngineWireSubsystem, Verbose,
         TEXT("blueprint_modify_scs completed in %.2f ms"),
         (FPlatformTime::Seconds() - HandlerStartTimeSec) * 1000.0);
  return true;
}
} // namespace McpBlueprintHandlers
