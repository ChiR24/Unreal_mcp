#include "Domains/MaterialAuthoring/McpMatPrivate.h"

namespace McpMaterialAuthoringHandlers
{
bool HandleDisconnectNodes(UEngineWireSubsystem* Bridge, const FString& RequestId, const FString& SubAction, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
  if (SubAction == TEXT("disconnect_nodes")) {
    LOAD_EDITABLE_MATERIAL_OR_FUNCTION_OR_RETURN();

    FString NodeId, PinName;
    Payload->TryGetStringField(TEXT("nodeId"), NodeId);
    Payload->TryGetStringField(TEXT("pinName"), PinName);
    if (McpRefuseNameHoldingNul(Bridge, RequestId, Socket, {{TEXT("nodeId"), NodeId}, {TEXT("pinName"), PinName}})) {
      return true;
    }

    // Every miss below used to answer "Disconnect operation completed." with nothing unplugged.
    // Disconnect from main / output node
    if (NodeId.IsEmpty() || NodeId == TEXT("Main")) {
      if (Material) {
        FExpressionInput* MainInput = PinName.IsEmpty() ? nullptr : GetMainMaterialInput(Material, NormalizeMaterialInputName(PinName));
        if (!MainInput) {
          Bridge->SendAutomationError(Socket, RequestId,
              FString::Printf(TEXT("'%s' is not a material output input. Main inputs: %s."), *PinName, *ListMainMaterialInputs(Material)),
              TEXT("PIN_NOT_FOUND"));
          return true;
        }
        MainInput->Expression = nullptr;
        FINALIZE_HOST();
        Bridge->SendAutomationResponse(Socket, RequestId, true,
                               TEXT("Disconnected from main material pin."), McpMaterialHostResult(HostOuter));
        return true;
      }
      // UMaterialFunction host — clear FunctionOutput's A.Expression by name (or all if empty)
      bool bCleared = false;
      for (UMaterialExpression *Expr : MCP_GET_FUNCTION_EXPRESSIONS(Function)) {
        if (UMaterialExpressionFunctionOutput *Out = Cast<UMaterialExpressionFunctionOutput>(Expr)) {
          if (PinName.IsEmpty() || Out->OutputName.ToString().Equals(PinName, ESearchCase::IgnoreCase)) {
            Out->A.Expression = nullptr;
            bCleared = true;
            if (!PinName.IsEmpty()) break;
          }
        }
      }
      if (!bCleared) {
        Bridge->SendAutomationError(Socket, RequestId,
            FString::Printf(TEXT("No function output named '%s'."), *PinName), TEXT("PIN_NOT_FOUND"));
        return true;
      }
      FINALIZE_HOST();
      Bridge->SendAutomationResponse(Socket, RequestId, true,
                             TEXT("Disconnected from function output."), McpMaterialHostResult(HostOuter));
      return true;
    }

    // Disconnect a specific input pin on a named expression
    UMaterialExpression *TargetExpr = FIND_EXPR_IN_HOST(NodeId);
    if (!TargetExpr) {
      Bridge->SendAutomationError(Socket, RequestId, TEXT("Target node not found."),
                          TEXT("NODE_NOT_FOUND"));
      return true;
    }

    // By property name first, then by label as connect_nodes matches them: a custom node's or a
    // function call's inputs ("OB", "UVs (Vector2)") are not properties, so they never unplugged.
    FString Available;
    FExpressionInput *Target = FindMaterialInputByNameOrLabel(TargetExpr, PinName, Available);
    if (!Target) {
      Bridge->SendAutomationError(Socket, RequestId,
          FString::Printf(TEXT("Input pin '%s' not found on %s. Its inputs: %s."), *PinName,
                          *TargetExpr->GetClass()->GetName(), Available.IsEmpty() ? TEXT("<none>") : *Available),
          TEXT("PIN_NOT_FOUND"));
      return true;
    }
    Target->Expression = nullptr;
    FINALIZE_HOST();
    Bridge->SendAutomationResponse(Socket, RequestId, true,
                           TEXT("Input pin disconnected."), McpMaterialHostResult(HostOuter));
    return true;
  }

  return false;
}
}
