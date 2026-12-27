// Copyright (c) 2025 EngineWire Contributors

using System;
using System.IO;
using System.Linq;
using UnrealBuildTool;

/**
 * EngineWire's bridge to ZoneGraph and the Mass plugins: build_environment's lane, traffic and lane agent actions. The
 * builder that rebuilds lanes, the shape updates, the lane profiles and the Mass fragments are C++ only, so they cannot
 * be reached by reflection as the World pack reaches its plugins. A plugin of its own so that ZoneGraph (and, where the
 * engine has them, MassGameplay, MassAI, MassCrowd and StateTree) are declared dependencies (EngineWireZoneGraph.uplugin
 * lists them) and EngineWire itself turns none of them on; it is off by default, and enable_plugin ZoneGraph turns it on
 * with ZoneGraph. The World pack keeps the actions' entries and refuses them with ZONEGRAPH_NOT_BUILT while this plugin
 * is off. Where this engine's ZoneGraph lacks the API the handlers are written against, nothing is linked and the
 * actions refuse with the reason; the lane agents likewise where Mass or the StateTree editing API is missing.
 *
 * The handlers share EngineWire's private helpers (Foundation/, Core/): the inline ones by header, the rest through
 * ENGINEWIRE_API.
 */
public class EngineWireZoneGraph : ModuleRules
{
    public EngineWireZoneGraph(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateIncludePaths.Add(Path.Combine(EngineWireModuleDirectory, "Private"));
        PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "Private"));
        PrivateDependencyModuleNames.AddRange(new string[] {
            "Core", "CoreUObject", "Engine", "Json", "Projects", "UnrealEd", "EngineWire", "RenderCore"
        });

        string EngineDir = Path.GetFullPath(Target.RelativeEnginePath);
        bool bHasZoneGraph = Detect(EngineDir, "ZONEGRAPH_API");
        if (bHasZoneGraph)
        {
            PrivateDependencyModuleNames.Add("ZoneGraph");
        }
        PrivateDefinitions.Add(bHasZoneGraph ? "MCP_HAS_ZONEGRAPH=1" : "MCP_HAS_ZONEGRAPH=0");
        // Mass agents on the lanes: the StateTree editor builds their behaviour, and the Mass modules are read in Play. Their
        // StateTree is built and compiled through the editor's editing subsystem with instanced structs from CoreUObject;
        // an engine without those can run no lane agents, and the pack answers their actions with UNSUPPORTED_VERSION. The
        // descriptor turns MassCrowd on where the engine has it, unless the project turns it off.
        ProjectDescriptor Project = Target.ProjectFile == null ? null : ProjectDescriptor.FromFile(Target.ProjectFile);
        bool bMassCrowdOff = Project?.Plugins?.Any(Reference => string.Equals(Reference.Name, "MassCrowd", StringComparison.OrdinalIgnoreCase) && !Reference.bEnabled) ?? false;
        bool bWantsMass = bHasZoneGraph && !bMassCrowdOff && Detect(EngineDir, "MASSCROWD_API");
        bool bEngineRunsAgents = Detect(EngineDir, "STATE_TREE_EDITING_SUBSYSTEM") && Detect(EngineDir, "CORE_INSTANCED_STRUCT");
        bool bHasMass = bWantsMass && bEngineRunsAgents;
        if (bHasMass)
        {
            PrivateDependencyModuleNames.AddRange(new string[] {
                "EditorScriptingUtilities", "StateTreeModule", "StateTreeEditorModule", "MassEntity"
            });
            // The plugins these come from are optional here, and the editor of a project it was built without the bridge skips
            // an optional plugin: a finished copy linked to them at load stopped that editor's start. They load at their first
            // use instead (functions only, no data), which the actions reach only with MassCrowd on (FMcpActionPack).
            string[] FromMassPlugins = { "MassCommon", "MassMovement", "MassSpawner", "MassRepresentation", "MassZoneGraphNavigation" };
            PrivateDependencyModuleNames.AddRange(FromMassPlugins);
            if (Target.Platform == UnrealTargetPlatform.Win64) PublicDelayLoadDLLs.AddRange(FromMassPlugins.Select(Name => string.Format("UnrealEditor-{0}.dll", Name)));
            // StateTree property bindings moved into their own module; before it they live in the StateTree modules.
            if (Detect(EngineDir, "PROPERTY_BINDING_UTILS")) PrivateDependencyModuleNames.Add("PropertyBindingUtils");
            if (Detect(EngineDir, "MASS_CORE_MODULE")) PrivateDependencyModuleNames.Add("MassCore");
        }
        PrivateDefinitions.Add(bHasMass ? "MCP_HAS_MASS=1" : "MCP_HAS_MASS=0");
        PrivateDefinitions.Add(bWantsMass && !bEngineRunsAgents ? "MCP_LANE_AGENTS_ENGINE_TOO_OLD=1" : "MCP_LANE_AGENTS_ENGINE_TOO_OLD=0");
        Console.WriteLine(string.Format("EngineWireZoneGraph: ZoneGraph {0}, Mass {1}", bHasZoneGraph ? "linked" : "API absent from this engine (its actions refused)",
            bHasMass ? "linked" : bWantsMass ? "absent (this engine's StateTree cannot build lane agents)" : "absent (MassCrowd off or not in this engine)"));
    }

    // EngineWire's own module folder: the bridges ship beside the EngineWire plugin.
    private string EngineWireModuleDirectory => Path.Combine(PluginDirectory, "..", "EngineWire", "Source", "EngineWire");

    // A FeatureDetection.json row, as EngineWire.Build.cs's shared EngineWireFeatures reads it.
    private bool Detect(string EngineDir, string Name)
    {
        return EngineWireFeatures.Detect(this, EngineDir, Name);
    }
}
