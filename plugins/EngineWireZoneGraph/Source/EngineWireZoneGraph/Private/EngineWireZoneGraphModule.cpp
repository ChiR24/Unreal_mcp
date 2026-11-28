// Copyright (c) 2025 EngineWire Contributors
//
// EngineWire's bridge to ZoneGraph and Mass (EngineWireZoneGraph.Build.cs says why it is a plugin of its own):
// build_environment's ZoneGraph lane and traffic actions (Lanes/), and the Mass agents that drive the lanes (Agents/)
// where MassCrowd is on too. EngineWireWorld keeps these actions' entries and refuses them while this plugin is off; once
// it is on, they come here, and where this engine lacks the API a part needs, its actions are refused here with the reason.

#include "McpActionPack.h"

#include "EngineWireSubsystem.h"
#include "Modules/ModuleManager.h"

#if MCP_HAS_ZONEGRAPH
#include "Lanes/McpLanes.h"
#endif
#if MCP_HAS_ZONEGRAPH && MCP_HAS_MASS
#include "Agents/McpLaneAgents.h"
#endif

namespace
{
#if !MCP_HAS_ZONEGRAPH
bool LanesNeedNewerEngine(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>&, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	Bridge.SendAutomationError(Socket, RequestId, TEXT("This engine's ZoneGraph plugin lacks the API EngineWire's ZoneGraph bridge is written against (the lane builder's shape hash), so nothing of it was linked: use a newer engine. Nothing was changed."), TEXT("ENGINE_VERSION_UNSUPPORTED"));
	return true;
}
#endif

#if !MCP_HAS_MASS
// The lane agents run on MassCrowd, and their StateTree is built through the editor's StateTree editing subsystem with
// CoreUObject's instanced structs (UE 5.5 and later); the build says which of those it lacked.
bool AgentsUnavailable(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>&, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
#if MCP_LANE_AGENTS_ENGINE_TOO_OLD
	Bridge.SendAutomationError(Socket, RequestId, TEXT("Mass lane agents need UE 5.5 or later: their StateTree is built with the StateTree editing subsystem and CoreUObject instanced structs, which this engine does not have. The lane graph actions (build_lane_graph, verify_lane_graph, simulate_traffic) work here. Nothing was changed."), TEXT("UNSUPPORTED_VERSION"));
#else
	Bridge.SendAutomationError(Socket, RequestId, TEXT("EngineWire's ZoneGraph bridge was built without MassCrowd (the project turns it off, or this engine has none): turn MassCrowd on (enable_plugin MassCrowd) and restart the editor to rebuild it. Nothing was changed."), TEXT("LANE_AGENTS_NOT_BUILT"));
#endif
	return true;
}
#endif
} // namespace

class FEngineWireZoneGraphModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override { Environment.Register(); }
	virtual void ShutdownModule() override
	{
		Environment.Unregister();
#if MCP_HAS_ZONEGRAPH && MCP_HAS_MASS
		McpLaneAgents::StopWatches();  // a watch left ticking would call into this module's code once it is unloaded
#endif
	}

private:
	FMcpActionPack Environment{TEXT("build_environment"), {
#if MCP_HAS_ZONEGRAPH
		{TEXT("verify_lane_graph"), &McpLanes::HandleVerifyLaneGraph, {TEXT("ZoneGraph")}},
		{TEXT("build_lane_graph"), &McpLanes::HandleBuildLaneGraph, {TEXT("ZoneGraph")}},
		{TEXT("simulate_traffic"), &McpLanes::HandleSimulateTraffic, {TEXT("ZoneGraph")}},
#else
		{TEXT("verify_lane_graph"), &LanesNeedNewerEngine, {TEXT("ZoneGraph")}},
		{TEXT("build_lane_graph"), &LanesNeedNewerEngine, {TEXT("ZoneGraph")}},
		{TEXT("simulate_traffic"), &LanesNeedNewerEngine, {TEXT("ZoneGraph")}},
#endif
#if MCP_HAS_MASS
		{TEXT("populate_lanes"), &McpLaneAgents::HandlePopulateLanes, {TEXT("ZoneGraph"), TEXT("MassCrowd")}},
		{TEXT("verify_lane_agents"), &McpLaneAgents::HandleVerifyLaneAgents, {TEXT("ZoneGraph"), TEXT("MassCrowd")}},
#else
		{TEXT("populate_lanes"), &AgentsUnavailable, {TEXT("ZoneGraph")}},
		{TEXT("verify_lane_agents"), &AgentsUnavailable, {TEXT("ZoneGraph")}},
#endif
	}};
};

IMPLEMENT_MODULE(FEngineWireZoneGraphModule, EngineWireZoneGraph)
