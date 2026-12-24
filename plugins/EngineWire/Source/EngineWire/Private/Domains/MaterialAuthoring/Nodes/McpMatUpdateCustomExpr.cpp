#include "Domains/MaterialAuthoring/McpMatPrivate.h"

#include "Core/Security/McpResolvedPaths.h"
#include "Foundation/HandlerUtils/McpTextEdits.h"

namespace McpMaterialAuthoringHandlers
{
bool HandleUpdateCustomExpression(UEngineWireSubsystem* Bridge, const FString& RequestId, const FString& SubAction, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
  if (SubAction == TEXT("update_custom_expression")) {
    LOAD_EDITABLE_MATERIAL_OR_FUNCTION_OR_RETURN();

    FString NodeId;
    Payload->TryGetStringField(TEXT("nodeId"), NodeId);
    if (NodeId.IsEmpty()) {
      Bridge->SendAutomationError(Socket, RequestId, TEXT("Missing 'nodeId'."), TEXT("INVALID_ARGUMENT"));
      return true;
    }

    UMaterialExpression *Expr = FIND_EXPR_IN_HOST(NodeId);
    if (!Expr) {
      Bridge->SendAutomationError(Socket, RequestId, TEXT("Node not found."), TEXT("NODE_NOT_FOUND"));
      return true;
    }

    UMaterialExpressionCustom *CustomExpr = Cast<UMaterialExpressionCustom>(Expr);
    if (!CustomExpr) {
      Bridge->SendAutomationError(Socket, RequestId, TEXT("Node is not a Custom Expression."), TEXT("INVALID_NODE_TYPE"));
      return true;
    }
    const FString Problem = CheckCustomExpressionPayload(Payload);
    if (!Problem.IsEmpty()) {
      Bridge->SendAutomationError(Socket, RequestId, Problem + TEXT(" Nothing was changed."), TEXT("INVALID_ARGUMENT"));
      return true;
    }

    FString NewCode;
    bool bNewCode = Payload->TryGetStringField(TEXT("code"), NewCode);
    // edits: places in the code there is, in place of all of it. One number of a skin's 6,000 characters took them all.
    TArray<TPair<FString, FString>> Edits;
    FString Error, ErrorCode;
    TArray<McpTextEdits::FPiece> Whole = {{TEXT("this node's code"), CustomExpr->Code.Replace(TEXT("\r\n"), TEXT("\n"))}};
    if (McpTextEdits::Read(Payload, Edits, Error, ErrorCode) && Edits.Num() > 0 &&
        McpTextEdits::Apply(Whole, Edits, TEXT("nowhere in this node's code: give the text exactly as it is there, spaces included"), Error, ErrorCode)) {
      bNewCode = true;
      NewCode = Whole[0].Text;
      // Two harmless pieces can join into a path outside those a caller is held to.
      const TSharedPtr<FJsonObject> Joined = MakeShared<FJsonObject>();
      Joined->SetStringField(TEXT("code"), NewCode);
      Error = McpResolvedPaths::Refusal(Joined);
      ErrorCode = McpResolvedPaths::RefusalCode();
    }
    if (!Error.IsEmpty()) {
      Bridge->SendAutomationError(Socket, RequestId, Error, ErrorCode);
      return true;
    }
    if (bNewCode) {
      CustomExpr->Code = NewCode;
    }

    FString NewDesc;
    if (Payload->TryGetStringField(TEXT("description"), NewDesc)) {
      CustomExpr->Description = NewDesc;
    }

    FString NewOutputType;
    if (Payload->TryGetStringField(TEXT("outputType"), NewOutputType)) {
      ECustomMaterialOutputType Type = CustomExpr->OutputType;
      ParseCustomOutputType(NewOutputType, Type);
      CustomExpr->OutputType = Type;
    }

    ApplyCustomInputs(CustomExpr, Payload);

    ApplyCustomAdditionalOutputs(CustomExpr, Payload);

    FINALIZE_HOST();

    TSharedPtr<FJsonObject> Result = McpMaterialHostResult(HostOuter);
    Result->SetStringField(TEXT("nodeId"), MCP_NODE_ID(Expr));
    Result->SetNumberField(TEXT("inputCount"), CustomExpr->Inputs.Num());
    Result->SetNumberField(TEXT("additionalOutputCount"), CustomExpr->AdditionalOutputs.Num());
    const FString Message = TEXT("Custom expression updated.");
    // A step of build_material_graph leaves the compile and the save to the batch, which does both once at its end.
    // A call of its own does both here, as compile_material does: it used to leave the material unsaved and say
    // nothing of a compile error, including the HLSL errors only the shader compile finds.
    if (FMcpResponseCaptureRegistry::Get().IsBatchStep(RequestId)) {
      Bridge->SendAutomationResponse(Socket, RequestId, true, Message, Result);
      return true;
    }
    McpWhenMaterialCompiled(Bridge, RequestId, Socket, HostOuter, [RequestId, Socket, Message, Result](UEngineWireSubsystem& Self, UObject& Host, const TArray<FString>& Errors) {
      // A material function compiles nothing of its own: it answers neither field.
      if (Host.IsA<UMaterial>()) {
        Result->SetBoolField(TEXT("compiled"), Errors.Num() == 0);
        Result->SetArrayField(TEXT("compileErrors"), McpHandlerUtils::ToJsonStringArray(Errors));
      }
      Result->SetBoolField(TEXT("saved"), McpSafeAssetSave(&Host));
      Self.SendAutomationResponse(Socket, RequestId, true, Errors.Num() > 0 ? Message + TEXT(" ") + McpDoesNotCompile(Errors) : Message, Result);
    });
    return true;
  }

  return false;
}
}
