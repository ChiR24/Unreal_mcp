// Copyright (c) 2025 EngineWire Contributors
//
// The Physics domain pack (v2 L3): the destruction and structural collapse actions, the Chaos cache actions (verify,
// record with a baseline compare, compare), the Chaos Flesh and Cloth asset actions (verify, make) and the Dataflow
// cloth actions (verify, make) and the orbit actions (compile_orbits, audit_orbits: Kepler orbits, Lambert transfers
// and validated clearance proofs, run in game by a director Blueprint of plain engine nodes), it adds to
// animation_physics.
// Geometry collections are engine modules, so verify_destruction and test_collapse need no plugin; make_destructible
// makes the collection's asset and actor, which the GeometryCollectionPlugin's editor support goes with.
// EngineWire's StartupModule loads this module, which links no plugin. The Chaos cache, Flesh and Cloth actions link
// their plugins, so they run in the EngineWireChaosCache, EngineWireFlesh and EngineWireCloth bridge plugins; this pack
// refuses them while those bridges are off.

#include "Destruction/McpDestruction.h"
#include "McpActionPack.h"
#include "Modules/ModuleManager.h"
#include "Orbits/McpOrbit.h"

class FEngineWirePhysicsModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override { Animation.Register(); }
	virtual void ShutdownModule() override { Animation.Unregister(); }

private:
	FMcpActionPack Animation{TEXT("animation_physics"), {
		{TEXT("verify_destruction"), &McpDestruction::HandleVerifyDestruction, {}},
		{TEXT("make_destructible"), &McpDestruction::HandleMakeDestructible, {TEXT("GeometryCollectionPlugin")}},
		{TEXT("test_collapse"), &McpDestruction::HandleTestCollapse, {}},
		{TEXT("verify_sim_cache"), nullptr, {TEXT("ChaosCaching")}, TEXT("EngineWireChaosCache")},
		{TEXT("record_sim_cache"), nullptr, {TEXT("ChaosCaching")}, TEXT("EngineWireChaosCache")},
		{TEXT("compare_sim_cache"), nullptr, {TEXT("ChaosCaching")}, TEXT("EngineWireChaosCache")},
		{TEXT("verify_flesh_asset"), nullptr, {TEXT("ChaosFlesh")}, TEXT("EngineWireFlesh")},
		{TEXT("make_flesh_asset"), nullptr, {TEXT("ChaosFlesh")}, TEXT("EngineWireFlesh")},
		{TEXT("compile_orbits"), &McpOrbit::HandleCompileOrbits, {}},
		{TEXT("audit_orbits"), &McpOrbit::HandleAuditOrbits, {}},
		{TEXT("verify_cloth_asset"), nullptr, {TEXT("ChaosClothAsset")}, TEXT("EngineWireCloth")},
		{TEXT("make_cloth_asset"), nullptr, {TEXT("ChaosClothAsset")}, TEXT("EngineWireCloth")},
		{TEXT("verify_cloth_dataflow"), nullptr, {TEXT("ChaosClothAsset")}, TEXT("EngineWireCloth")},
		{TEXT("make_cloth_dataflow"), nullptr, {TEXT("ChaosClothAsset")}, TEXT("EngineWireCloth")},
	}};
};

IMPLEMENT_MODULE(FEngineWirePhysicsModule, EngineWirePhysics)
