#include "Domains/Blueprint/McpBPActionContext.h"
#include "Domains/Blueprint/McpHoldCompiles.h"
#include "K2Node_FunctionEntry.h"
#include "K2Node_FunctionResult.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetSaveRegistry.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPAssetLoad.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPCompileHelpers.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/Blueprint/McpBlueprintUtils.h"

#include "Engine/Blueprint.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "EdGraphSchema_K2.h"
#include "EdGraph/EdGraphPin.h"
#include "Foundation/McpOwnTransaction.h"

namespace McpBlueprintHandlers {
bool HandleBlueprintAddFunction(const FBlueprintActionContext &Context) {
  MCP_BLUEPRINT_ACTION_LOCALS(Context);
  if (ActionMatchesPattern(TEXT("add_function"))) {
    FString Path = RequireBlueprintPath(Context, TEXT("blueprint_add_function"));
    if (Path.IsEmpty()) {
      return true;
    }

    FString FuncName;
    // Feature #5: Accept 'functionName', 'name', or 'memberName' for parameter
    // consistency
    if (!LocalPayload->TryGetStringField(TEXT("functionName"), FuncName) ||
        FuncName.IsEmpty()) {
      if (!LocalPayload->TryGetStringField(TEXT("name"), FuncName) ||
          FuncName.IsEmpty()) {
        LocalPayload->TryGetStringField(TEXT("memberName"), FuncName);
      }
    }
    if (FuncName.TrimStartAndEnd().IsEmpty()) {
      Bridge.SendAutomationError(
          RequestingSocket, RequestId,
          TEXT("functionName, name, or memberName required. Example: "
               "{\"functionName\": \"MyFunction\"}"),
          TEXT("INVALID_ARGUMENT"));
      return true;
    }

    const TArray<TSharedPtr<FJsonValue>> *InputsField = nullptr;
    LocalPayload->TryGetArrayField(TEXT("inputs"), InputsField);
    const TArray<TSharedPtr<FJsonValue>> *OutputsField = nullptr;
    LocalPayload->TryGetArrayField(TEXT("outputs"), OutputsField);
    TArray<TSharedPtr<FJsonValue>> Inputs =
        (InputsField && InputsField->Num() > 0)
            ? *InputsField
            : TArray<TSharedPtr<FJsonValue>>();
    TArray<TSharedPtr<FJsonValue>> Outputs =
        (OutputsField && OutputsField->Num() > 0)
            ? *OutputsField
            : TArray<TSharedPtr<FJsonValue>>();
    // A type no pin takes became a wildcard pin, a nameless entry was skipped, and the function answered success.
    FString BadParam = McpBlueprintUtils::DescribeInvalidParam(Inputs, TEXT("inputs"));
    BadParam = BadParam.IsEmpty() ? McpBlueprintUtils::DescribeInvalidParam(Outputs, TEXT("outputs")) : BadParam;
    // Local variables, the My Blueprint panel's: {name, type, defaultValue}. A const override (an EQS context's
    // ProvideLocationsSet) can build its answer only in one, as it may not write the Blueprint's own variables.
    const TArray<TSharedPtr<FJsonValue>> *LocalsField = nullptr;
    LocalPayload->TryGetArrayField(TEXT("localVariables"), LocalsField);
    const TArray<TSharedPtr<FJsonValue>> Locals = LocalsField ? *LocalsField : TArray<TSharedPtr<FJsonValue>>();
    BadParam = BadParam.IsEmpty() ? McpBlueprintUtils::DescribeInvalidParam(Locals, TEXT("localVariables")) : BadParam;
    if (!BadParam.IsEmpty()) {
      Bridge.SendAutomationError(RequestingSocket, RequestId, BadParam, TEXT("TYPE_RESOLUTION_FAILED"));
      return true;
    }
    // Omitted, a new function keeps the editor default: public.
    const bool bIsPublic = LocalPayload->HasField(TEXT("isPublic"))
                               ? GetJsonBoolField(LocalPayload, TEXT("isPublic"))
                               : true;
    const bool bPure = GetJsonBoolField(LocalPayload, TEXT("pure"));
    // Entry and return node guids (FunctionTerminatorGuid): build_graph aliases a step's
    // id to the entry node and "<id>_return" to the return node, so its body steps can wire them.


    FString Normalized;
    UBlueprint *Blueprint = LoadBlueprintOrReply(Context, Path, Normalized);
    const FString RegistryKey = !Normalized.IsEmpty() ? Normalized : Path;
    if (!Blueprint) {
      return true;
    }

    UE_LOG(LogEngineWireSubsystem, Log,
           TEXT("HandleBlueprintAction: blueprint_add_function begin Path=%s "
                "RequestId=%s"),
           *RegistryKey, *RequestId);

    UEdGraph *ExistingGraph = FindFunctionGraph(Blueprint, FuncName);

    // An existing function is reused only as it is: a pure, inputs or outputs it
    // does not have would otherwise be reported as applied and silently missing.
    const FString Mismatch = ExistingGraph ? DescribeFunctionSignatureMismatch(ExistingGraph, LocalPayload) : FString();
    if (!Mismatch.IsEmpty()) {
      Bridge.SendAutomationError(RequestingSocket, RequestId, FString::Printf(TEXT("Function '%s' already exists and %s. "
          "Remove it first (remove_function), or pick another functionName."), *ExistingGraph->GetName(), *Mismatch),
          TEXT("FUNCTION_EXISTS"));
      return true;
    }
    if (ExistingGraph) {
      TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
      Resp->SetStringField(TEXT("blueprintPath"), RegistryKey);
      Resp->SetStringField(TEXT("functionName"), ExistingGraph->GetName());
      Resp->SetStringField(TEXT("note"), TEXT("Function already exists"));
      Resp->SetStringField(TEXT("nodeGuid"), FunctionTerminatorGuid(ExistingGraph, true));
      const FString ExistingResult = FunctionTerminatorGuid(ExistingGraph, false);
      if (!ExistingResult.IsEmpty()) {
        Resp->SetStringField(TEXT("resultNodeGuid"), ExistingResult);
      }
      Bridge.SendAutomationResponse(RequestingSocket, RequestId, true,
                             TEXT("Function already exists"), Resp, FString());
      return true;
    }

    // A name the parent lets a Blueprint override (a widget's OnKeyDown) is made as that override, with its
    // signature: a plain function of that name compiled as a new one the engine never called.
    FString OverrideRefusal;
    UClass *const OverrideClass = ResolveFunctionOverride(Blueprint, FuncName, LocalPayload, OverrideRefusal);
    if (!OverrideRefusal.IsEmpty()) {
      Bridge.SendAutomationError(RequestingSocket, RequestId, OverrideRefusal, TEXT("INVALID_ARGUMENT"));
      return true;
    }

    // One undo step, as the editor's own Add Function takes, closed before the compile and save. Without it the call
    // left none: undo took back the call before this one, and a failed script's rollback left the function in place.
    FMcpOwnTransaction Transaction(FText::FromString(TEXT("Add Function")));
    Blueprint->Modify();
    UEdGraph *NewGraph = FBlueprintEditorUtils::CreateNewGraph(
        Blueprint, FName(*FuncName), UEdGraph::StaticClass(),
        UEdGraphSchema_K2::StaticClass());
    if (!NewGraph) {
      Transaction.Drop();
      Bridge.SendAutomationError(RequestingSocket, RequestId,
                             TEXT("Failed to create function graph"),
                             TEXT("GRAPH_UNAVAILABLE"));
      return true;
    }

    // AddFunctionGraph makes the entry and return nodes once, from the parent's signature for an override;
    // creating them before it as well left a duplicate entry node behind to clean up.
    FBlueprintEditorUtils::AddFunctionGraph<UClass>(Blueprint, NewGraph, /*bIsUserCreated=*/OverrideClass == nullptr, OverrideClass);

    UK2Node_FunctionEntry *EntryNode = McpBlueprintUtils::FirstNodeOfClass<UK2Node_FunctionEntry>(NewGraph);
    UK2Node_FunctionResult *ResultNode = McpBlueprintUtils::FirstNodeOfClass<UK2Node_FunctionResult>(NewGraph);

    // The entry hands the parameters out. Made as its inputs, they were left out whenever the engine made the node's pins
    // anew (CanCreateUserDefinedPin), as it does for a parameter of another Blueprint's class when that one compiles.
    FEngineWire_AddUserPins(EntryNode, Inputs, EGPD_Output);

    // A freshly created function graph contains only the entry node; the result
    // node (which owns the function's return-value pins) is created lazily when
    // an output is first added. Without it the loop below fell back to the entry
    // node and added the outputs there as EGPD_Output pins — which an entry node
    // exposes as additional *input* parameters, so declared outputs showed up as
    // inputs at the call site. Create the result node so outputs land on it.
    if (Outputs.Num() > 0 && !ResultNode) {
      FGraphNodeCreator<UK2Node_FunctionResult> ResultCreator(*NewGraph);
      ResultNode = ResultCreator.CreateNode(/*bSelectNewNode=*/false);
      if (ResultNode && EntryNode) {
        ResultNode->NodePosX = EntryNode->NodePosX + 480;
        ResultNode->NodePosY = EntryNode->NodePosY;
      }
      if (ResultNode) {
        ResultCreator.Finalize();
      }
    }

    // Outputs were declared but the result node could not be created: fail loudly
    // instead of silently dropping the outputs (no silent no-op).
    if (Outputs.Num() > 0 && !ResultNode) {
      FBlueprintEditorUtils::RemoveGraph(Blueprint, NewGraph, EGraphRemoveFlags::MarkTransient);
      Transaction.Drop();
      Bridge.SendAutomationError(
          RequestingSocket, RequestId,
          TEXT("Failed to create function result node for declared outputs."),
          TEXT("GRAPH_UNAVAILABLE"));
      return true;
    }

    // Function outputs are the *input* pins of the result node — data flows
    // into the return node. Adding them to the entry node, or with EGPD_Output,
    // is what turned declared outputs into extra inputs.
    if (ResultNode) {
      FEngineWire_AddUserPins(ResultNode, Outputs, EGPD_Input);
    }

    // Wire the entry node's exec output to the result node's exec input so the
    // function actually executes through the return node. The editor makes this
    // connection by default when a function declares outputs; without it the
    // return node is never reached, so declared outputs come back as their
    // defaults at runtime even though the Blueprint compiles.
    if (EntryNode && ResultNode) {
      const UEdGraphSchema_K2 *K2Schema = GetDefault<UEdGraphSchema_K2>();
      UEdGraphPin *EntryThenPin = K2Schema->FindExecutionPin(*EntryNode, EGPD_Output);
      UEdGraphPin *ResultExecPin = K2Schema->FindExecutionPin(*ResultNode, EGPD_Input);
      if (EntryThenPin && ResultExecPin && EntryThenPin->LinkedTo.Num() == 0) {
        K2Schema->TryCreateConnection(EntryThenPin, ResultExecPin);
      }
    }

    // isPublic is the Access Specifier the Details panel shows. It used to be
    // echoed back as applied and never set.
    if (EntryNode && LocalPayload->HasField(TEXT("isPublic"))) {
      EntryNode->Modify();
      EntryNode->ClearExtraFlags(FUNC_AccessSpecifiers);
      EntryNode->AddExtraFlags(bIsPublic ? FUNC_Public : FUNC_Private);
    }
    // The Details panel's Pure checkbox: call sites get no exec pins.
    if (EntryNode && bPure) {
      EntryNode->Modify();
      EntryNode->AddExtraFlags(FUNC_BlueprintPure);
    }

    for (const TSharedPtr<FJsonValue> &Local : Locals) {
      const TSharedPtr<FJsonObject> L = Local->AsObject();
      FBlueprintEditorUtils::AddLocalVariable(Blueprint, NewGraph, FName(*GetJsonStringField(L, TEXT("name"))),
                                              McpBlueprintUtils::ResolvePinType(GetJsonStringField(L, TEXT("type"))).PinType,
                                              GetJsonStringField(L, TEXT("defaultValue")));
    }
    Transaction.Keep();
    FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
    if (McpCompileHolds() == 0) {
      McpSafeCompileBlueprint(Blueprint);
    }
    // Throttled, so a build_graph batch's save deferral holds for this step too.
    const bool bSaved = SaveLoadedAssetThrottled(Blueprint);

    SendBlueprintAddFunctionResult(Bridge, RequestId, RequestingSocket,
                                   Blueprint, RegistryKey, FuncName, bIsPublic,
                                   Inputs, Outputs, bSaved,
                                   FunctionTerminatorGuid(NewGraph, true),
                                   FunctionTerminatorGuid(NewGraph, false), OverrideClass);
    return true;
  }

  return false;
}
} // namespace McpBlueprintHandlers
