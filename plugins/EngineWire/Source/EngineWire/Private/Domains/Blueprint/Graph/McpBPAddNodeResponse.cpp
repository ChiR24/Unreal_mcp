#include "Domains/Blueprint/McpBPActionContext.h"
#include "Domains/Blueprint/Timeline/McpBPTimeline.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

namespace McpBlueprintHandlers {
void SendBlueprintAddNodeResult(
    UEngineWireSubsystem &Bridge, const FString &RequestId,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket,
    const FString &RegistryKey, UEdGraph *TargetGraph, UEdGraphNode *NewNode,
    float PosX, float PosY, bool bSaved,
    const FString &NodeName, const FString &FunctionName,
    const FString &VariableName, const FString &MovedNote) {
  TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
  Result->SetStringField(TEXT("blueprintPath"), RegistryKey);
  Result->SetStringField(TEXT("graphName"), TargetGraph->GetName());
  Result->SetStringField(TEXT("nodeClass"), NewNode->GetClass()->GetName());
  // Where it landed: a taken or unnamed position put it elsewhere, and the one asked for was reported.
  Result->SetNumberField(TEXT("posX"), NewNode->NodePosX);
  Result->SetNumberField(TEXT("posY"), NewNode->NodePosY);
  Result->SetBoolField(TEXT("saved"), bSaved);
  Result->SetStringField(TEXT("nodeGuid"), NewNode->NodeGuid.ToString());
  // The spelling connect_pins and delete_node take, as every other create answers it.
  Result->SetStringField(TEXT("nodeId"), NewNode->NodeGuid.ToString());
  if (!NodeName.IsEmpty()) {
    Result->SetStringField(TEXT("nodeName"), NodeName);
  }
  if (!FunctionName.IsEmpty()) {
    Result->SetStringField(TEXT("functionName"), FunctionName);
  }
  if (!VariableName.IsEmpty()) {
    Result->SetStringField(TEXT("variableName"), VariableName);
  }
  McpDescribeTimelineNode(NewNode, Result);

  Bridge.SendAutomationResponse(RequestingSocket, RequestId, true,
                                TEXT("Node added.") + MovedNote, Result, FString());

  UE_LOG(LogEngineWireSubsystem, Log,
         TEXT("HandleBlueprintAction: blueprint_add_node completed Path=%s "
              "nodeGuid=%s"),
         *RegistryKey, *NewNode->NodeGuid.ToString());
}
}
