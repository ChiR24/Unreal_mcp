// Copyright (c) 2025 EngineWire Contributors

using System;
using System.IO;
using UnrealBuildTool;

/**
 * EngineWire's bridge to TextureGraph: PBR texture graphs compiled from a node DAG (manage_geometry
 * compile_texture_graph), which link the plugin's TextureGraph and TextureGraphEngine modules. The bridge is a plugin
 * of its own so that TextureGraph is a declared dependency (EngineWireTextureGraph.uplugin lists it) and EngineWire
 * itself links nothing it does not list. It is off by default, and enable_plugin TextureGraph turns it on with
 * TextureGraph. Where this engine's Texture Graph lacks the API the handler is written against, nothing is linked and
 * the action refuses with the reason. Three FeatureDetection.json rows name that API together, since no one marker is
 * newer than all it uses: TEXTURE_GRAPH_API (pin compatibility asked of the graph), TEXTURE_GRAPH_OUTPUT_EXPORT (the
 * export flag in an output's settings, which replaced the output's own flag in 5.6) and TEXTURE_GRAPH_EXPORT_ALL (the
 * export task's argument the handler passes by position).
 *
 * The handlers share EngineWire's private helpers (Foundation/, Core/): the inline ones by header, the rest through
 * ENGINEWIRE_API.
 */
public class EngineWireTextureGraph : ModuleRules
{
    public EngineWireTextureGraph(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateIncludePaths.Add(Path.Combine(EngineWireModuleDirectory, "Private"));
        PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "Private"));
        PrivateDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "Json", "Projects", "UnrealEd", "AssetRegistry", "EditorScriptingUtilities", "AssetTools", "MeshDescription", "StaticMeshDescription", "EngineWire" });

        string EngineDir = Path.GetFullPath(Target.RelativeEnginePath);
        bool bLinked = Detect(EngineDir, "TEXTURE_GRAPH_API") && Detect(EngineDir, "TEXTURE_GRAPH_OUTPUT_EXPORT")
            && Detect(EngineDir, "TEXTURE_GRAPH_EXPORT_ALL")
            && EngineWireFeatures.Supports(EngineDir, Target.Platform, "TextureGraph/TextureGraph.uplugin");
        if (bLinked)
        {
            PrivateDependencyModuleNames.AddRange(new string[] { "TextureGraph", "TextureGraphEngine", "RenderCore", "ImageCore" });
        }
        PrivateDefinitions.Add(bLinked ? "MCP_HAS_TEXTURE_GRAPH=1" : "MCP_HAS_TEXTURE_GRAPH=0");
        Console.WriteLine("EngineWireTextureGraph: TextureGraph " + (bLinked ? "linked" : "API absent from this engine (its actions refused)"));
    }

    // EngineWire's own module folder: the bridges ship beside the EngineWire plugin.
    private string EngineWireModuleDirectory => Path.Combine(PluginDirectory, "..", "EngineWire", "Source", "EngineWire");

    // A FeatureDetection.json row, as EngineWire.Build.cs's shared EngineWireFeatures reads it.
    private bool Detect(string EngineDir, string Name)
    {
        return EngineWireFeatures.Detect(this, EngineDir, Name);
    }
}
