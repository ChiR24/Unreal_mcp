// Copyright (c) 2025 EngineWire Contributors

using System;
using System.IO;
using System.Linq;
using UnrealBuildTool;

/**
 * EngineWire's bridge to DMXEngine and DMXProtocol: DMX libraries (manage_sequence verify_dmx_library, patch_dmx_fixtures), which link that plugin's modules. The bridge is a plugin of
 * its own so that the plugin is a declared dependency (EngineWireDMX.uplugin lists it) and EngineWire itself
 * links nothing it does not list; it is off by default, and enable_plugin DMXEngine turns it on with DMXEngine.
 * Where this engine's DMXEngine lacks the API the handlers are written against (FeatureDetection.json), nothing is
 * linked and the actions refuse with the reason.
 *
 * The handlers share EngineWire's private helpers (Foundation/, Core/): the inline ones by header, the rest through
 * ENGINEWIRE_API.
 */
public class EngineWireDMX : ModuleRules
{
    public EngineWireDMX(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateIncludePaths.Add(Path.Combine(EngineWireModuleDirectory, "Private"));
        PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "Private"));
        PrivateDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "Json", "Projects", "UnrealEd", "AssetRegistry", "EditorScriptingUtilities", "EngineWire", "RenderCore" });

        string EngineDir = Path.GetFullPath(Target.RelativeEnginePath);
        bool bLinked = Detect(EngineDir, "DMX_LIBRARY_API");
        if (bLinked)
        {
            PrivateDependencyModuleNames.AddRange(new string[] { "DMXRuntime", "DMXProtocol" });
        }
        PrivateDefinitions.Add(bLinked ? "MCP_HAS_DMX=1" : "MCP_HAS_DMX=0");
        Console.WriteLine("EngineWireDMX: DMXEngine " + (bLinked ? "linked" : "API absent from this engine (its actions refused)"));
    }

    // EngineWire's own module folder: the bridges ship beside the EngineWire plugin.
    private string EngineWireModuleDirectory => Path.Combine(PluginDirectory, "..", "EngineWire", "Source", "EngineWire");

    // A FeatureDetection.json row, as EngineWire.Build.cs's shared EngineWireFeatures reads it.
    private bool Detect(string EngineDir, string Name)
    {
        return EngineWireFeatures.Detect(this, EngineDir, Name);
    }
}
