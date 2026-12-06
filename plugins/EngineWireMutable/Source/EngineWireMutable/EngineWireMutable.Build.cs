// Copyright (c) 2025 EngineWire Contributors

using System;
using System.IO;
using System.Linq;
using UnrealBuildTool;

/**
 * EngineWire's bridge to Mutable: Mutable customizable objects (animation_physics verify_customizable_object, make_customizable_object), which link that plugin's modules. The bridge is a plugin of
 * its own so that the plugin is a declared dependency (EngineWireMutable.uplugin lists it) and EngineWire itself
 * links nothing it does not list; it is off by default, and enable_plugin Mutable turns it on with Mutable.
 * Where this engine's Mutable lacks the API the handlers are written against (FeatureDetection.json), nothing is
 * linked and the actions refuse with the reason.
 *
 * The handlers share EngineWire's private helpers (Foundation/, Core/): the inline ones by header, the rest through
 * ENGINEWIRE_API.
 */
public class EngineWireMutable : ModuleRules
{
    public EngineWireMutable(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateIncludePaths.Add(Path.Combine(EngineWireModuleDirectory, "Private"));
        PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "Private"));
        PrivateDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "Json", "Projects", "UnrealEd", "AssetRegistry", "EditorScriptingUtilities", "AssetTools", "MeshDescription", "StaticMeshDescription", "EngineWire", "RenderCore" });

        string EngineDir = Path.GetFullPath(Target.RelativeEnginePath);
        bool bLinked = Detect(EngineDir, "MUTABLE_INSTANCE_API") && Detect(EngineDir, "MUTABLE_COMPILE_PARAMS") && Detect(EngineDir, "MUTABLE_GRAPH_PIN_TYPES") && Detect(EngineDir, "MUTABLE_INSTANCE_COMPONENTS");
        if (bLinked)
        {
            PrivateDependencyModuleNames.AddRange(new string[] { "CustomizableObject", "CustomizableObjectEditor" });
        }
        PrivateDefinitions.Add(bLinked ? "MCP_HAS_MUTABLE=1" : "MCP_HAS_MUTABLE=0");
        Console.WriteLine("EngineWireMutable: Mutable " + (bLinked ? "linked" : "API absent from this engine (its actions refused)"));
    }

    // EngineWire's own module folder: the bridges ship beside the EngineWire plugin.
    private string EngineWireModuleDirectory => Path.Combine(PluginDirectory, "..", "EngineWire", "Source", "EngineWire");

    // A FeatureDetection.json row, as EngineWire.Build.cs's shared EngineWireFeatures reads it.
    private bool Detect(string EngineDir, string Name)
    {
        return EngineWireFeatures.Detect(this, EngineDir, Name);
    }
}
