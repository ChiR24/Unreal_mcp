// Copyright (c) 2025 EngineWire Contributors

using System;
using System.IO;
using System.Linq;
using UnrealBuildTool;

/**
 * EngineWire's bridge to nDisplay: nDisplay cluster configurations (manage_sequence verify_ndisplay_config, make_ndisplay_config), which link that plugin's modules. The bridge is a plugin of
 * its own so that the plugin is a declared dependency (EngineWireNDisplay.uplugin lists it) and EngineWire itself
 * links nothing it does not list; it is off by default, and enable_plugin nDisplay turns it on with nDisplay.
 * Where this engine's nDisplay lacks the API the handlers are written against (FeatureDetection.json), nothing is
 * linked and the actions refuse with the reason.
 *
 * The handlers share EngineWire's private helpers (Foundation/, Core/): the inline ones by header, the rest through
 * ENGINEWIRE_API.
 */
public class EngineWireNDisplay : ModuleRules
{
    public EngineWireNDisplay(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateIncludePaths.Add(Path.Combine(EngineWireModuleDirectory, "Private"));
        PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "Private"));
        PrivateDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "Json", "Projects", "UnrealEd", "AssetRegistry", "EditorScriptingUtilities", "AssetTools", "EngineWire", "RenderCore" });

        string EngineDir = Path.GetFullPath(Target.RelativeEnginePath);
        bool bLinked = Detect(EngineDir, "NDISPLAY_CONFIG_API")
            && EngineWireFeatures.Supports(EngineDir, Target.Platform, "Runtime/nDisplay/nDisplay.uplugin");
        if (bLinked)
        {
            PrivateDependencyModuleNames.AddRange(new string[] { "DisplayCluster", "DisplayClusterConfiguration", "Kismet" });
        }
        PrivateDefinitions.Add(bLinked ? "MCP_HAS_NDISPLAY=1" : "MCP_HAS_NDISPLAY=0");
        Console.WriteLine("EngineWireNDisplay: nDisplay " + (bLinked ? "linked" : "API absent from this engine (its actions refused)"));
    }

    // EngineWire's own module folder: the bridges ship beside the EngineWire plugin.
    private string EngineWireModuleDirectory => Path.Combine(PluginDirectory, "..", "EngineWire", "Source", "EngineWire");

    // A FeatureDetection.json row, as EngineWire.Build.cs's shared EngineWireFeatures reads it.
    private bool Detect(string EngineDir, string Name)
    {
        return EngineWireFeatures.Detect(this, EngineDir, Name);
    }
}
