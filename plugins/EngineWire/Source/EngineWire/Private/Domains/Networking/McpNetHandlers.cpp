#include "Domains/Networking/McpNetPrivate.h"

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

    struct FNetworkingRoute
    {
        const TCHAR* Name;
        bool (*Handler)(FNetworkingActionContext& Context);
    };

    static const FNetworkingRoute Routes[] = {
        {TEXT("set_property_replicated"), HandleSetPropertyReplicated},
        {TEXT("set_replication_condition"), HandleSetReplicationCondition},
        {TEXT("configure_net_update_frequency"), HandleConfigureNetUpdateFrequency},
        {TEXT("configure_net_priority"), HandleConfigureNetPriority},
        {TEXT("set_net_dormancy"), HandleSetNetDormancy},
        {TEXT("configure_replication_graph"), HandleConfigureReplicationGraph},
        {TEXT("create_rpc_function"), HandleCreateRpcFunction},
        {TEXT("configure_rpc_validation"), HandleConfigureRpcValidation},
        {TEXT("set_rpc_reliability"), HandleSetRpcReliability},
        {TEXT("set_owner"), HandleSetOwner},
        {TEXT("set_autonomous_proxy"), HandleSetAutonomousProxy},
        {TEXT("check_has_authority"), HandleCheckHasAuthority},
        {TEXT("check_is_locally_controlled"), HandleCheckIsLocallyControlled},
        {TEXT("configure_net_cull_distance"), HandleConfigureNetCullDistance},
        {TEXT("set_always_relevant"), HandleSetAlwaysRelevant},
        {TEXT("set_only_relevant_to_owner"), HandleSetOnlyRelevantToOwner},
        {TEXT("set_replicated_using"), HandleSetReplicatedUsing},
        {TEXT("configure_push_model"), HandleConfigurePushModel},
        {TEXT("configure_client_prediction"), HandleConfigureClientPrediction},
        {TEXT("configure_server_correction"), HandleConfigureServerCorrection},
        {TEXT("configure_movement_prediction"), HandleConfigureMovementPrediction},
        {TEXT("add_network_prediction_data"), HandleAddNetworkPredictionData},
        {TEXT("configure_net_driver"), HandleConfigureNetDriver},
        {TEXT("set_net_role"), HandleSetNetRole},
        {TEXT("configure_replicated_movement"), HandleConfigureReplicatedMovement},
        {TEXT("get_networking_info"), HandleGetNetworkingInfo},
        {TEXT("audit_replication"), HandleAuditReplication},
        {TEXT("test_matchmaking"), HandleMatchmakingWithoutSessions},
    };

    for (const FNetworkingRoute& Route : Routes)
    {
        if (SubAction == Route.Name)
        {
            return Route.Handler(Context);
        }
    }

    return false;
}
