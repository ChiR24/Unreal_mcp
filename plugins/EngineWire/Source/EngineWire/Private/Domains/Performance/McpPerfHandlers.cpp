#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Core/Routing/McpConsolidatedActionRouting.h"

#include "Domains/Performance/Allocate/McpBudgetAllocate.h"
#include "Domains/Performance/Budget/McpFrameBudget.h"
#include "Domains/Performance/Manifest/McpPerfBudgets.h"
#include "Domains/Performance/McpPerfPrivate.h"
#include "Domains/Performance/ShipReadiness/McpShipReadiness.h"
#include "Domains/Performance/Residency/McpTextureResidency.h"

bool UEngineWireSubsystem::HandlePerformanceAction(
    const FString& RequestId,
    const FString& Action,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
    // Reached only through system_control's sub-route, which claimed the sub-action and wrote it into the payload.
    const FString Lower = McpConsolidatedActions::GetPayloadSubAction(Payload);

    if (Lower == TEXT("fit_frame_budget"))
    {
        return McpFrameBudget::Handle(this, RequestId, Payload, RequestingSocket);
    }
    if (Lower == TEXT("get_budgets"))
    {
        return McpPerfBudgets::HandleGet(*this, RequestId, Payload, RequestingSocket);
    }
    if (Lower == TEXT("set_budgets"))
    {
        return McpPerfBudgets::HandleSet(*this, RequestId, Payload, RequestingSocket);
    }
    if (Lower == TEXT("allocate_budgets"))
    {
        return McpBudgetAllocate::Handle(*this, RequestId, Payload, RequestingSocket);
    }
    if (Lower == TEXT("audit_ship_readiness"))
    {
        return McpShipReadiness::Handle(*this, RequestId, Payload, RequestingSocket);
    }
    if (Lower == TEXT("texture_residency"))
    {
        return McpTextureResidency::Handle(*this, RequestId, Payload, RequestingSocket);
    }
    if (Lower == TEXT("audit_budgets"))
    {
        return McpPerfBudgets::HandleAudit(*this, RequestId, Payload, RequestingSocket);
    }

    const McpPerformanceHandlers::FPerformanceActionContext Context{
        *this,
        RequestId,
        Payload,
        RequestingSocket,
        Lower,
        CurrentRequestOrigin};

    return McpPerformanceHandlers::HandleProfilingAction(Context) ||
           McpPerformanceHandlers::HandleRenderingSettingsAction(Context) ||
           McpPerformanceHandlers::HandleActorMergeAction(Context) ||
           McpPerformanceHandlers::HandleAdvancedOptimizationAction(Context);
}
