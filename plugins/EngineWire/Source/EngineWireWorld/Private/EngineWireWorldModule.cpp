// Copyright (c) 2025 EngineWire Contributors
//
// The World domain pack (v2 L3 WorldPCG): the actions it adds to build_environment (with the world compilers and audits:
// vegetation, buildings and city blocks, floor plans, roads, weathering and decals, interiors, archviz views, weather
// cycles, terrain) and manage_asset (harden_mesh), each with the engine plugins it
// reaches by reflection (McpActionPack.h). EngineWire's StartupModule loads this module. The lane graph and lane agent
// actions run in EngineWire's EngineWireZoneGraph bridge plugin, which links ZoneGraph and Mass: this pack keeps their
// entries and refuses them with ZONEGRAPH_PLUGIN_NOT_ENABLED when ZoneGraph is off, else with ZONEGRAPH_NOT_BUILT while the
// bridge is off. The OpenUSD actions are answered here with the reader the EngineWireUSD bridge plugin offers
// (McpUsdBridge.h), or refused with USD_NOT_BUILT where it is absent.

#include "McpActionPack.h"

#include "Domains/Environment/ArchViz/McpArchViz.h"
#include "Domains/Environment/Buildings/McpBuilding.h"
#include "Domains/Environment/Decals/McpDecalPlacement.h"
#include "Domains/Environment/Decals/McpWeathering.h"
#include "Domains/Environment/FloorPlans/McpFloorPlan.h"
#include "Domains/Environment/Interiors/McpInterior.h"
#include "Domains/Environment/Roads/McpRoadNetwork.h"
#include "Domains/Environment/Roads/McpRoadPlan.h"
#include "Domains/Environment/Weather/McpWeatherCycle.h"
#include "Domains/Foliage/Vegetation/McpVegetation.h"
#include "Domains/Landscape/Terrain/McpTerrainCompile.h"
#include "Mesh/McpMeshHarden.h"
#include "Modules/ModuleManager.h"
#include "Underwater/McpUnderwater.h"
#include "Usd/McpUsdActions.h"
#include "Water/McpWaterVerify.h"

namespace McpStreaming
{
bool HandlePredictStreaming(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
}

namespace McpWaterVerify
{
bool HandleGenerateRivers(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleFitBuoyancy(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
}

namespace
{
// The archviz handlers take the bridge by pointer.
bool CompileArchVizViews(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	return McpArchViz::HandleCompileArchVizViews(&Bridge, RequestId, Payload, Socket);
}

bool AuditArchVizViews(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	return McpArchViz::HandleAuditArchVizViews(&Bridge, RequestId, Payload, Socket);
}
} // namespace

class FEngineWireWorldModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		Environment.Register();
		Assets.Register();
	}

	virtual void ShutdownModule() override
	{
		Environment.Unregister();
		Assets.Unregister();
	}

private:
	FMcpActionPack Environment{TEXT("build_environment"), {
		{TEXT("verify_water"), &McpWaterVerify::HandleVerifyWater, {TEXT("Water")}},
		{TEXT("generate_rivers"), &McpWaterVerify::HandleGenerateRivers, {TEXT("Water")}},
		{TEXT("fit_buoyancy"), &McpWaterVerify::HandleFitBuoyancy, {TEXT("Water")}},
		{TEXT("verify_underwater"), &McpUnderwater::HandleVerifyUnderwater, {}},
		{TEXT("setup_swimming"), &McpUnderwater::HandleSetupSwimming, {TEXT("Water")}},
		{TEXT("predict_streaming"), &McpStreaming::HandlePredictStreaming, {}},
		{TEXT("compile_vegetation"), &McpVegetation::HandleCompileVegetation, {}},
		{TEXT("audit_vegetation"), &McpVegetation::HandleAuditVegetation, {}},
		{TEXT("compile_building"), &McpBuilding::HandleCompileBuilding, {}},
		{TEXT("audit_building"), &McpBuilding::HandleAuditBuilding, {}},
		{TEXT("compile_city_block"), &McpBuilding::HandleCompileCityBlock, {}},
		{TEXT("compile_floor_plan"), &McpFloorPlan::HandleCompileFloorPlan, {}},
		{TEXT("plan_road"), &McpRoadPlanning::HandlePlanRoad, {}},
		{TEXT("plan_road_network"), &McpRoadNetwork::HandlePlanRoadNetwork, {}},
		{TEXT("compile_weathering"), &McpWeathering::HandleCompileWeathering, {}},
		{TEXT("audit_decals"), &McpWeathering::HandleAuditDecals, {}},
		{TEXT("place_decals"), &McpDecalPlacement::HandlePlaceDecals, {}},
		{TEXT("compile_interior"), &McpInterior::HandleCompileInterior, {}},
		{TEXT("audit_interior"), &McpInterior::HandleAuditInterior, {}},
		{TEXT("compile_archviz_views"), &CompileArchVizViews, {}},
		{TEXT("audit_archviz_views"), &AuditArchVizViews, {}},
		{TEXT("compile_weather_cycle"), &McpWeatherCycle::HandleCompileWeatherCycle, {}},
		{TEXT("audit_weather_cycle"), &McpWeatherCycle::HandleAuditWeatherCycle, {}},
		{TEXT("compile_terrain"), &McpTerrainCompiling::HandleCompileTerrain, {}},
		{TEXT("audit_terrain"), &McpTerrainCompiling::HandleAuditTerrain, {}},
		{TEXT("verify_lane_graph"), nullptr, {TEXT("ZoneGraph")}, TEXT("EngineWireZoneGraph")},
		{TEXT("build_lane_graph"), nullptr, {TEXT("ZoneGraph")}, TEXT("EngineWireZoneGraph")},
		{TEXT("simulate_traffic"), nullptr, {TEXT("ZoneGraph")}, TEXT("EngineWireZoneGraph")},
		{TEXT("populate_lanes"), nullptr, {TEXT("ZoneGraph"), TEXT("MassCrowd")}, TEXT("EngineWireZoneGraph")},
		{TEXT("verify_lane_agents"), nullptr, {TEXT("ZoneGraph"), TEXT("MassCrowd")}, TEXT("EngineWireZoneGraph")},
	}};
	FMcpActionPack Assets{TEXT("manage_asset"), {
		{TEXT("harden_mesh"), &McpMeshHarden::HandleHardenMesh, {}},
		{TEXT("verify_usd"), &McpUsdActions::HandleVerifyUsd, {}},
		{TEXT("open_usd_stage"), &McpUsdActions::HandleOpenUsdStage, {TEXT("USDImporter")}},
		{TEXT("sync_usd_stage"), &McpUsdActions::HandleSyncUsdStage, {TEXT("USDImporter")}},
	}};
};

IMPLEMENT_MODULE(FEngineWireWorldModule, EngineWireWorld)
