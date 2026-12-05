#include "McpPCGPrivate.h"
#include "Biome/McpBiomeHandlers.h"
#include "Decompile/McpPlacementGraph.h"

#if MCP_HAS_PCG

// manage_pcg, answered for the core module's route through this pack (EngineWirePCGModule.cpp).
bool McpPCGHandlers::HandleManagePCGAction(
    UEngineWireSubsystem& Subsystem, const FString& RequestId, const FString& Action,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    UEngineWireSubsystem* Self = &Subsystem;
    if (!Payload.IsValid())
    {
        Self->SendAutomationError(Socket, RequestId, TEXT("Missing payload."), TEXT("INVALID_PAYLOAD"));
        return true;
    }

    const FString SubAction = McpConsolidatedActions::GetPayloadSubAction(Payload);

    const bool bSave = GetJsonBoolField(Payload, TEXT("save"), true);
    // The level-scoped actions save the level only when asked: the default wrote every other unsaved change in it,
    // and on a level never saved it answered SAVE_FAILED for a call that had done everything else.
    const bool bLevelSave = GetJsonBoolField(Payload, TEXT("save"), false);

    if (SubAction == TEXT("create_pcg_graph"))
    {
        return McpPCGHandlers::HandleCreatePCGGraph(Self, RequestId, Payload, Socket, bSave);
    }

    if (SubAction == TEXT("create_pcg_subgraph"))
    {
        return McpPCGHandlers::HandleCreatePCGSubgraph(Self, RequestId, Payload, Socket, bSave);
    }

    if (SubAction == TEXT("execute_pcg_graph"))
    {
        return McpPCGHandlers::HandleExecutePCGGraph(Self, RequestId, Payload, Socket, bLevelSave);
    }

    if (SubAction == TEXT("compile_biome"))
    {
        return McpBiome::HandleCompileBiome(Self, RequestId, Payload, Socket);
    }

    if (SubAction == TEXT("decompile_placement"))
    {
        return McpPlacement::HandleDecompilePlacement(Self, RequestId, Payload, Socket);
    }

    if (SubAction == TEXT("verify_biome"))
    {
        return McpBiome::HandleVerifyBiome(Self, RequestId, Payload, Socket);
    }

    if (SubAction == TEXT("set_pcg_partition_grid_size"))
    {
        return McpPCGHandlers::HandleSetPCGPartitionGridSize(Self, RequestId, Payload, Socket, bLevelSave);
    }

    // The rest edit a graph: an unknown sub-action is named as one before graphPath is asked for (it answered "Missing
    // 'graphPath'" for a typo).
    const bool bAddNode = SubAction == TEXT("add_pcg_node") || McpPCGHandlers::IsPCGNodeCreationAction(SubAction);
    if (!bAddNode && SubAction != TEXT("connect_pcg_pins") && SubAction != TEXT("set_pcg_node_settings"))
    {
        Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("Unknown PCG subAction: %s"), *SubAction), TEXT("INVALID_SUBACTION"));
        return true;
    }
    FString GraphRawPath = McpGetFirstStringField(Payload, {TEXT("graphPath"), TEXT("assetPath")});
    if (GraphRawPath.IsEmpty())
    {
        Self->SendAutomationError(Socket, RequestId, TEXT("Missing 'graphPath'."), TEXT("INVALID_ARGUMENT"));
        return true;
    }

    FString GraphPath;
    FString Error;
    UPCGGraph* Graph = McpPCGHandlers::LoadPCGAsset<UPCGGraph>(GraphRawPath, TEXT("PCG graph"), GraphPath, Error);
    if (!Graph)
    {
        Self->SendAutomationError(Socket, RequestId, Error, TEXT("ASSET_NOT_FOUND"));
        return true;
    }

    if (bAddNode)
    {
        return McpPCGHandlers::HandleAddPCGNode(Self, RequestId, SubAction, Payload, Socket, bSave, Graph, GraphPath);
    }

    if (SubAction == TEXT("connect_pcg_pins"))
    {
        return McpPCGHandlers::HandleConnectPCGPins(Self, RequestId, Payload, Socket, bSave, Graph, GraphPath);
    }

    return McpPCGHandlers::HandleSetPCGNodeSettings(Self, RequestId, SubAction, Payload, Socket, bSave, Graph, GraphPath);
}

#endif // MCP_HAS_PCG
