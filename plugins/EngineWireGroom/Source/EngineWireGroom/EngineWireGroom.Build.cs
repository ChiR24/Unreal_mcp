// Copyright (c) 2025 EngineWire Contributors

using System;
using System.IO;
using System.Linq;
using UnrealBuildTool;

/**
 * EngineWire's bridge to HairStrands: grooms (animation_physics verify_groom, make_groom, bind_groom), which link the
 * plugin's HairStrandsCore module. The bridge is a plugin of its own so that HairStrands is a declared dependency
 * (EngineWireGroom.uplugin lists it) and EngineWire itself links nothing it does not list: a prebuilt EngineWire in a
 * project with HairStrands off keeps its Character pack. It is off by default, and enable_plugin HairStrands turns it
 * on with HairStrands. Where this engine's HairStrands lacks the API the handlers are written against
 * (FeatureDetection.json GROOM_EDIT_API), nothing is linked and the actions refuse with the reason.
 *
 * The handlers share EngineWire's private helpers (Foundation/, Core/): the inline ones by header, the rest through
 * ENGINEWIRE_API.
 */
public class EngineWireGroom : ModuleRules
{
    public EngineWireGroom(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateIncludePaths.Add(Path.Combine(EngineWireModuleDirectory, "Private"));
        PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "Private"));
        PrivateDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "Json", "Projects", "UnrealEd", "AssetRegistry", "EditorScriptingUtilities", "AssetTools", "MeshDescription", "StaticMeshDescription", "EngineWire", "RenderCore" });

        string EngineDir = Path.GetFullPath(Target.RelativeEnginePath);
        bool bLinked = Detect(EngineDir, "GROOM_EDIT_API");
        if (bLinked)
        {
            PrivateDependencyModuleNames.AddRange(new string[] { "HairStrandsCore" });
        }
        PrivateDefinitions.Add(bLinked ? "MCP_HAS_GROOM=1" : "MCP_HAS_GROOM=0");
        Console.WriteLine("EngineWireGroom: HairStrands " + (bLinked ? "linked" : "API absent from this engine (its actions refused)"));
    }

    // EngineWire's own module folder: the bridges ship beside the EngineWire plugin.
    private string EngineWireModuleDirectory => Path.Combine(PluginDirectory, "..", "EngineWire", "Source", "EngineWire");

    // A FeatureDetection.json row, as EngineWire.Build.cs's shared EngineWireFeatures reads it.
    private bool Detect(string EngineDir, string Name)
    {
        return EngineWireFeatures.Detect(this, EngineDir, Name);
    }
}
