#include "Domains/Networking/McpNetPrivate.h"
#include "Foundation/Blueprint/McpBlueprintUndoStep.h"

#include "Interfaces/IPluginManager.h"

namespace
{
// test_matchmaking runs in the online sessions pack, which links the Online Subsystem and so is loaded only where its
// modules load (EngineWireModule.cpp): a call that reaches the core found no such pack. EngineWire.uplugin lists both
// plugins, so the engine turns them on wherever it has them and the target was built with them.
bool HandleMatchmakingWithoutSessions(McpNetworkingHandlers::FNetworkingActionContext& Context)
{
    const bool bInEngine = IPluginManager::Get().FindPlugin(TEXT("OnlineSubsystem")).IsValid()
        && IPluginManager::Get().FindPlugin(TEXT("OnlineSubsystemUtils")).IsValid();
    Context.Bridge.SendAutomationError(Context.RequestingSocket, Context.RequestId,
        bInEngine
            ? TEXT("test_matchmaking runs in EngineWire's online sessions pack, which loads only where the OnlineSubsystem and OnlineSubsystemUtils "
                   "modules load, and they did not load in this editor (built without them, or they failed: the editor's log says which).")
            : TEXT("test_matchmaking runs in EngineWire's online sessions pack, which needs the OnlineSubsystem and OnlineSubsystemUtils plugins, "
                   "and this engine does not have them."),
        TEXT("ONLINE_SUBSYSTEM_UNAVAILABLE"));
    return true;
}
} // namespace

bool UEngineWireSubsystem::HandleManageNetworkingAction(
    const FString& RequestId,
    const FString& Action,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
    using namespace McpNetworkingHandlers;

    const FString SubAction = GetJsonStringField(Payload, TEXT("subAction"));
    TSharedPtr<FJsonObject> ResultJson = McpHandlerUtils::CreateResultObject();
    FNetworkingActionContext Context{*this, RequestId, Payload, RequestingSocket, ResultJson};

    // What a route changes in the Blueprint it names: its variables and graphs, or its class defaults. One undo step is
    // handed over for either. None of these handlers opened one, so undo took back the call before them.
    enum class EEdits : uint8
    {
        Nothing,
        Blueprint,
        ClassDefaults
    };
    struct FNetworkingRoute
    {
        const TCHAR* Name;
        bool (*Handler)(FNetworkingActionContext& Context);
        EEdits Edits;
    };

    static const FNetworkingRoute Routes[] = {
        {TEXT("set_property_replicated"), HandleSetPropertyReplicated, EEdits::Blueprint},
        {TEXT("set_replication_condition"), HandleSetReplicationCondition, EEdits::Blueprint},
        {TEXT("configure_net_update_frequency"), HandleConfigureNetUpdateFrequency, EEdits::ClassDefaults},
        {TEXT("configure_net_priority"), HandleConfigureNetPriority, EEdits::ClassDefaults},
        {TEXT("set_net_dormancy"), HandleSetNetDormancy, EEdits::ClassDefaults},
        {TEXT("configure_replication_graph"), HandleConfigureReplicationGraph, EEdits::ClassDefaults},
        {TEXT("create_rpc_function"), HandleCreateRpcFunction, EEdits::Blueprint},
        {TEXT("configure_rpc_validation"), HandleConfigureRpcValidation, EEdits::Blueprint},
        {TEXT("set_rpc_reliability"), HandleSetRpcReliability, EEdits::Blueprint},
        {TEXT("set_owner"), HandleSetOwner, EEdits::Nothing},
        {TEXT("set_autonomous_proxy"), HandleSetAutonomousProxy, EEdits::Blueprint},
        {TEXT("check_has_authority"), HandleCheckHasAuthority, EEdits::Nothing},
        {TEXT("check_is_locally_controlled"), HandleCheckIsLocallyControlled, EEdits::Nothing},
        {TEXT("configure_net_cull_distance"), HandleConfigureNetCullDistance, EEdits::ClassDefaults},
        {TEXT("set_always_relevant"), HandleSetAlwaysRelevant, EEdits::ClassDefaults},
        {TEXT("set_only_relevant_to_owner"), HandleSetOnlyRelevantToOwner, EEdits::ClassDefaults},
        {TEXT("set_replicated_using"), HandleSetReplicatedUsing, EEdits::Blueprint},
        {TEXT("configure_push_model"), HandleConfigurePushModel, EEdits::Blueprint},
        {TEXT("configure_client_prediction"), HandleConfigureClientPrediction, EEdits::ClassDefaults},
        {TEXT("configure_server_correction"), HandleConfigureServerCorrection, EEdits::ClassDefaults},
        {TEXT("configure_movement_prediction"), HandleConfigureMovementPrediction, EEdits::ClassDefaults},
        {TEXT("add_network_prediction_data"), HandleAddNetworkPredictionData, EEdits::Blueprint},
        {TEXT("configure_net_driver"), HandleConfigureNetDriver, EEdits::Nothing},
        {TEXT("set_net_role"), HandleSetNetRole, EEdits::ClassDefaults},
        {TEXT("configure_replicated_movement"), HandleConfigureReplicatedMovement, EEdits::ClassDefaults},
        {TEXT("get_networking_info"), HandleGetNetworkingInfo, EEdits::Nothing},
        {TEXT("audit_replication"), HandleAuditReplication, EEdits::Nothing},
        {TEXT("test_matchmaking"), HandleMatchmakingWithoutSessions, EEdits::Nothing},
    };

    for (const FNetworkingRoute& Route : Routes)
    {
        if (SubAction == Route.Name)
        {
            const FMcpBlueprintHandOver Step(
                Route.Edits == EEdits::Nothing ? nullptr : LoadBlueprintFromPath(GetJsonStringField(Payload, TEXT("blueprintPath"))),
                SubAction, Route.Edits == EEdits::ClassDefaults ? &McpRecordClassDefaults : nullptr);
            return Route.Handler(Context);
        }
    }

    return false;
}
