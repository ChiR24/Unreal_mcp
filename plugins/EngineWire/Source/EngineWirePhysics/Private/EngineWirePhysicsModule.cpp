// Copyright (c) 2025 EngineWire Contributors
//
// The Physics domain pack (v2 L3): the destruction and structural collapse actions, the Chaos cache actions (verify,
// record with a baseline compare, compare), the Chaos Flesh and Cloth asset actions (verify, make) and the Dataflow
// cloth actions (verify, make), the orbit actions (compile_orbits, audit_orbits: Kepler orbits, Lambert transfers and
// validated clearance proofs) and the flight actions (compile_flight, audit_flight: 6-DOF trim, MIL-F-8785C modes and
// their tuning, and a validated gust proof) and compile_vehicle / audit_vehicle (a placed Chaos car tuned by dual-number LM, and its handling read from its own
// settings: linear modes, grip limit, the per-step stopping cap and a validated spin proof), compile_weather_surfaces /
// audit_weather_surfaces (snow and wetness by sky exposure, after Fearing 2000, baked to maps shown by an overlay material) and
// compile_fire_spread / audit_fire_spread (Rothermel surface fire spread over a fuel grid with interval-proven arrival bounds)
// and compile_physics_puzzle / audit_physics_puzzle (crates, plates, gates and bridges on a level's platforms: jumps and
// bridge rests proven by interval arithmetic, the plan or the conflict by answer set programming, generated puzzles solvable),
// each run in game by a director Blueprint of plain engine nodes, it adds
// to animation_physics.
// Geometry collections are engine modules, so verify_destruction and test_collapse need no plugin; make_destructible
// makes the collection's asset and actor, which the GeometryCollectionPlugin's editor support goes with.
// EngineWire's StartupModule loads this module, which links no plugin. The Chaos cache, Flesh and Cloth actions link
// their plugins, so they run in the EngineWireChaosCache, EngineWireFlesh and EngineWireCloth bridge plugins; this pack
// refuses them while those bridges are off.

#include "Destruction/McpDestruction.h"
#include "Fire/McpFire.h"
#include "McpActionPack.h"
#include "Modules/ModuleManager.h"
#include "Flight/McpFlight.h"
#include "Orbits/McpOrbit.h"
#include "Puzzle/McpPuzzle.h"
#include "Soil/McpSoil.h"
#include "Vehicle/McpVehicleAudit.h"
#include "Weather/McpWeather.h"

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
		{TEXT("compile_flight"), &McpFlight::HandleCompileFlight, {}},
		{TEXT("audit_flight"), &McpFlight::HandleAuditFlight, {}},
		{TEXT("compile_vehicle"), &McpVehicle::HandleCompileVehicle, {}},
		{TEXT("audit_vehicle"), &McpVehicle::HandleAuditVehicle, {}},
		{TEXT("compile_weather_surfaces"), &McpWeather::HandleCompileWeather, {}},
		{TEXT("audit_weather_surfaces"), &McpWeather::HandleAuditWeather, {}},
		{TEXT("compile_fire_spread"), &McpFire::HandleCompileFire, {}},
		{TEXT("audit_fire_spread"), &McpFire::HandleAuditFire, {}},
		{TEXT("compile_physics_puzzle"), &McpPuzzle::HandleCompilePuzzle, {}},
		{TEXT("audit_physics_puzzle"), &McpPuzzle::HandleAuditPuzzle, {}},
		{TEXT("compile_soil_sinkage"), &McpSoil::HandleCompileSoil, {}},
		{TEXT("audit_soil_sinkage"), &McpSoil::HandleAuditSoil, {}},
		{TEXT("verify_cloth_asset"), nullptr, {TEXT("ChaosClothAsset")}, TEXT("EngineWireCloth")},
		{TEXT("make_cloth_asset"), nullptr, {TEXT("ChaosClothAsset")}, TEXT("EngineWireCloth")},
		{TEXT("verify_cloth_dataflow"), nullptr, {TEXT("ChaosClothAsset")}, TEXT("EngineWireCloth")},
		{TEXT("make_cloth_dataflow"), nullptr, {TEXT("ChaosClothAsset")}, TEXT("EngineWireCloth")},
	}};
};

IMPLEMENT_MODULE(FEngineWirePhysicsModule, EngineWirePhysics)
