// Copyright (c) 2025 EngineWire Contributors

using System;
using System.IO;
using System.Linq;
using UnrealBuildTool;

/**
 * EngineWire's bridge to ChaosFlesh and TetMeshing: Chaos Flesh assets (animation_physics verify_flesh_asset, make_flesh_asset), which link that plugin's modules. The bridge is a plugin of
 * its own so that the plugin is a declared dependency (EngineWireFlesh.uplugin lists it) and EngineWire itself
 * links nothing it does not list; it is off by default, and enable_plugin ChaosFlesh turns it on with ChaosFlesh.
 * Where this engine's ChaosFlesh lacks the API the handlers are written against (FeatureDetection.json), nothing is
 * linked and the actions refuse with the reason.
 *
 * The handlers share EngineWire's private helpers (Foundation/, Core/): the inline ones by header, the rest through
 * ENGINEWIRE_API.
 */
public class EngineWireFlesh : ModuleRules
{
    public EngineWireFlesh(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateIncludePaths.Add(Path.Combine(EngineWireModuleDirectory, "Private"));
        PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "Private"));
        PrivateDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "Json", "Projects", "UnrealEd", "AssetRegistry", "EditorScriptingUtilities", "AssetTools", "PhysicsCore", "Chaos", "ChaosCore", "GeometryCore", "GeometryCollectionEngine", "MeshConversion", "MeshDescription", "StaticMeshDescription", "EngineWire", "RenderCore" });

        string EngineDir = Path.GetFullPath(Target.RelativeEnginePath);
        bool bLinked = Detect(EngineDir, "CHAOS_FLESH_API");
        if (bLinked)
        {
            PrivateDependencyModuleNames.AddRange(new string[] { "ChaosFlesh", "ChaosFleshEngine", "TetMeshing" });
        }
        PrivateDefinitions.Add(bLinked ? "MCP_HAS_FLESH=1" : "MCP_HAS_FLESH=0");
        Console.WriteLine("EngineWireFlesh: ChaosFlesh " + (bLinked ? "linked" : "API absent from this engine (its actions refused)"));
    }

    // EngineWire's own module folder: the bridges ship beside the EngineWire plugin.
    private string EngineWireModuleDirectory => Path.Combine(PluginDirectory, "..", "EngineWire", "Source", "EngineWire");

    // A FeatureDetection.json row, as EngineWire.Build.cs's shared EngineWireFeatures reads it.
    private bool Detect(string EngineDir, string Name)
    {
        return EngineWireFeatures.Detect(this, EngineDir, Name);
    }
}
