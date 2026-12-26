#include "Domains/MaterialAuthoring/McpMatEditStep.h"

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Foundation/McpOwnTransaction.h"

#include "Materials/Material.h"
#include "Materials/MaterialExpression.h"
#include "Materials/MaterialFunction.h"

namespace McpMatEditStepParts
{
FText Title(const TSharedPtr<FJsonObject>& Payload)
{
    FString Action;
    if (Payload.IsValid())
    {
        Payload->TryGetStringField(TEXT("subAction"), Action);
    }
    return FText::FromString(Action.IsEmpty() ? FString(TEXT("Edit Material Graph")) : TEXT("Material: ") + Action);
}
} // namespace McpMatEditStepParts

FMcpMaterialEditStep::FMcpMaterialEditStep(UObject* Host, const TSharedPtr<FJsonObject>& Payload)
    : Transaction(McpMatEditStepParts::Title(Payload))
{
    if (!Host)
    {
        return;
    }
    FMcpOwnTransaction::Record(Host);
    // A material instance holds its overrides itself: there is no graph to record with it.
    UMaterial* Material = Cast<UMaterial>(Host);
    UMaterialFunction* Function = Cast<UMaterialFunction>(Host);
    if (!Material && !Function)
    {
        return;
    }
    if (UObject* Data = Material ? MCP_MATERIAL_GRAPH_HOLDER(Material) : MCP_MATERIAL_GRAPH_HOLDER(Function))
    {
        FMcpOwnTransaction::Record(Data);
    }
    for (UMaterialExpression* Expression : (Material ? MCP_GET_MATERIAL_EXPRESSIONS(Material) : MCP_GET_FUNCTION_EXPRESSIONS(Function)))
    {
        FMcpOwnTransaction::Record(Expression);
    }
}
