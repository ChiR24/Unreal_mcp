// Copyright (c) 2025 EngineWire Contributors

using System;
using System.IO;
using UnrealBuildTool;

/**
 * EngineWire's bridge to ChaosCaching: Chaos simulation caches (animation_physics verify_sim_cache, record_sim_cache,
 * compare_sim_cache), which link that plugin's module. The bridge is a plugin of its own so that ChaosCaching is a
 * declared dependency (EngineWireChaosCache.uplugin lists it) and EngineWire itself links nothing it does not list; it is
 * off by default, and enable_plugin ChaosCaching turns it on with ChaosCaching. Where this engine's ChaosCaching lacks
 * the API the handlers are written against (caches that record channels, a manager that evaluates on demand:
 * FeatureDetection.json), nothing is linked and the actions refuse with the reason.
 *
 * The handlers share EngineWire's private helpers (Foundation/, Core/): the inline ones by header, the rest through
 * ENGINEWIRE_API.
 */
public class EngineWireChaosCache : ModuleRules
{
    public EngineWireChaosCache(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateIncludePaths.Add(Path.Combine(EngineWireModuleDirectory, "Private"));
        PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "Private"));
        PrivateDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "Json", "Projects", "UnrealEd", "AssetRegistry", "EditorScriptingUtilities", "AssetTools", "PhysicsCore", "Chaos", "ChaosCore", "GeometryCore", "GeometryCollectionEngine", "EngineWire", "RenderCore" });

        string EngineDir = Path.GetFullPath(Target.RelativeEnginePath);
        bool bLinked = Detect(EngineDir, "CHAOS_CACHE_API") && Detect(EngineDir, "CHAOS_CACHE_CHANNELS") && Detect(EngineDir, "CHAOS_CACHE_EVALUATE");
        if (bLinked)
        {
            PrivateDependencyModuleNames.Add("ChaosCaching");
        }
        PrivateDefinitions.Add(bLinked ? "MCP_HAS_SIM_CACHE=1" : "MCP_HAS_SIM_CACHE=0");
        Console.WriteLine("EngineWireChaosCache: ChaosCaching " + (bLinked ? "linked" : "API absent from this engine (its actions refused)"));
    }

    // EngineWire's own module folder: the bridges ship beside the EngineWire plugin.
    private string EngineWireModuleDirectory => Path.Combine(PluginDirectory, "..", "EngineWire", "Source", "EngineWire");

    // A FeatureDetection.json row, read by EngineWire's one shared reader (EngineWire.Build.cs).
    private bool Detect(string EngineDir, string Name)
    {
        return EngineWireFeatures.Detect(this, EngineDir, Name);
    }
}
