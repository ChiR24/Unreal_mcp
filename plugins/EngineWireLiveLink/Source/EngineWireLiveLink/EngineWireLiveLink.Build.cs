// Copyright (c) 2025 EngineWire Contributors

using System;
using System.IO;
using System.Linq;
using UnrealBuildTool;

/**
 * EngineWire's bridge to LiveLink: Live Link bindings (manage_sequence verify_live_link, bind_live_link_subject), which link that plugin's modules. The bridge is a plugin of
 * its own so that the plugin is a declared dependency (EngineWireLiveLink.uplugin lists it) and EngineWire itself
 * links nothing it does not list; it is off by default, and enable_plugin LiveLink turns it on with LiveLink.
 * Where this engine's LiveLink lacks the API the handlers are written against (FeatureDetection.json), nothing is
 * linked and the actions refuse with the reason.
 *
 * The handlers share EngineWire's private helpers (Foundation/, Core/): the inline ones by header, the rest through
 * ENGINEWIRE_API.
 */
public class EngineWireLiveLink : ModuleRules
{
    public EngineWireLiveLink(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateIncludePaths.Add(Path.Combine(EngineWireModuleDirectory, "Private"));
        PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "Private"));
        PrivateDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "Json", "Projects", "UnrealEd", "AssetRegistry", "EditorScriptingUtilities", "EngineWire" });

        string EngineDir = Path.GetFullPath(Target.RelativeEnginePath);
        bool bLinked = Detect(EngineDir, "LIVELINK_COMPONENTS_API");
        if (bLinked)
        {
            PrivateDependencyModuleNames.AddRange(new string[] { "LiveLinkInterface", "LiveLink", "LiveLinkComponents" });
        }
        PrivateDefinitions.Add(bLinked ? "MCP_HAS_LIVELINK=1" : "MCP_HAS_LIVELINK=0");
        Console.WriteLine("EngineWireLiveLink: LiveLink " + (bLinked ? "linked" : "API absent from this engine (its actions refused)"));
    }

    // EngineWire's own module folder: the bridges ship beside the EngineWire plugin.
    private string EngineWireModuleDirectory => Path.Combine(PluginDirectory, "..", "EngineWire", "Source", "EngineWire");

    // A FeatureDetection.json row, as EngineWire.Build.cs's shared EngineWireFeatures reads it.
    private bool Detect(string EngineDir, string Name)
    {
        return EngineWireFeatures.Detect(this, EngineDir, Name);
    }
}
