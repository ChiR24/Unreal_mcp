// Copyright (c) 2025 EngineWire Contributors

using System;
using System.IO;
using UnrealBuildTool;

#pragma warning disable CS0436 // a rules class shared across files: see EngineWire.Build.cs

/**
 * The Physics domain pack (v2 L3): destruction and structural collapse (animation_physics verify_destruction,
 * make_destructible, test_collapse), orbits and flight. It links no plugin, so it loads in every project. Simulation
 * caches (verify_sim_cache, record_sim_cache, compare_sim_cache), Chaos Flesh assets (verify_flesh_asset,
 * make_flesh_asset) and Chaos Cloth assets and Dataflow cloth (verify_cloth_asset, make_cloth_asset,
 * verify_cloth_dataflow, make_cloth_dataflow) link their plugins, so they run in the EngineWireChaosCache,
 * EngineWireFlesh and EngineWireCloth bridge plugins, each listing its plugin; this pack refuses them with
 * CHAOSCACHE_NOT_BUILT, FLESH_NOT_BUILT and CLOTH_NOT_BUILT while that bridge is off.
 *
 * Orbital mechanics (compile_orbits, audit_orbits) needs no plugin: Kepler orbits, Lambert transfers and the validated
 * clearance proofs are EngineWire's own math (Foundation/Solvers/Validated), and the orbits run in the game as a
 * director Blueprint of plain engine nodes.
 *
 * Geometry collections are engine modules (GeometryCollectionEngine, Chaos), linked always; the facades that keep a
 * structure's anchors and connection graph are detected from the engine's files (GC_STRUCTURE), and where they are
 * missing the destruction actions are refused with DESTRUCTION_NOT_BUILT. Voronoi cutting runs in the EngineWirePlanarCut
 * bridge plugin, which lists PlanarCut (enable_plugin PlanarCut turns both on); while it is off make_destructible keeps
 * each source piece whole. The handlers share EngineWire's private helpers (Foundation/, Core/): the inline ones
 * by header, the rest through ENGINEWIRE_API.
 */
public class EngineWirePhysics : ModuleRules
{
    public EngineWirePhysics(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "..", "EngineWire", "Private"));
        PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "Private"));
        PrivateDependencyModuleNames.AddRange(new string[] {
            "Core", "CoreUObject", "Engine", "Json", "Projects", "UnrealEd", "AssetRegistry", "AssetTools", "EditorScriptingUtilities", "EngineWire", "RenderCore",
            "PhysicsCore", "Chaos", "ChaosCore", "ChaosVehiclesCore", "GeometryCore", "GeometryCollectionEngine", "EngineWireASP"
        });

        string EngineDir = Path.GetFullPath(Target.RelativeEnginePath);
        PrivateDefinitions.Add(Detect(EngineDir, "BODY_INERTIA_CONDITIONING") ? "MCP_HAS_BODY_INERTIA_CONDITIONING=1" : "MCP_HAS_BODY_INERTIA_CONDITIONING=0");
        // The destruction pack builds on the connection graph with contact areas and the damage model (5.3 on).
        bool bHasStructure = Detect(EngineDir, "GC_STRUCTURE") && Detect(EngineDir, "GC_DAMAGE_MODEL") && Detect(EngineDir, "GC_CONTACT_AREA_METHOD");
        PrivateDefinitions.Add(bHasStructure ? "MCP_HAS_DESTRUCTION=1" : "MCP_HAS_DESTRUCTION=0");
        Console.WriteLine("EngineWirePhysics: structure facades " + (bHasStructure ? "present" : "absent (destruction refused)"));
    }

    // A FeatureDetection.json row, read by EngineWire's one shared reader (EngineWire.Build.cs).
    private bool Detect(string EngineDir, string Name)
    {
        return EngineWireFeatures.Detect(this, EngineDir, Name);
    }
}
