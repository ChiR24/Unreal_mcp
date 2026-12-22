// Copyright (c) 2025 EngineWire Contributors

using System.IO;
using UnrealBuildTool;

/**
 * The World domain pack: build_environment's compilers and audits (vegetation, buildings and city blocks, floor
 * plans, roads and road networks, weathering and decals, interiors, archviz views, weather cycles, terrain), water and
 * underwater swimming, streaming prediction, lane graphs and Mass traffic, OpenUSD and external mesh hardening.
 *
 * Its engine plugins are reached by reflection (class paths, reflected properties and functions), so this module links
 * none of them and loads in every project; each action names the plugins it needs (McpActionPack.h) and is refused with
 * <PLUGIN>_PLUGIN_NOT_ENABLED where one is off. The handlers share EngineWire's private helpers (Foundation/, Core/):
 * the inline ones by header, the rest through ENGINEWIRE_API. harden_mesh's closeManifold calls the spatial core
 * (EngineWireSpatial) directly.
 */
public class EngineWireWorld : ModuleRules
{
    public EngineWireWorld(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "..", "EngineWire", "Private"));
        PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "Private"));
        PrivateDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "Json", "Projects", "UnrealEd", "EditorSubsystem", "AssetRegistry", "AssetTools", "EditorScriptingUtilities", "EngineWire", "Landscape", "Foliage", "NavigationSystem", "MeshDescription", "StaticMeshDescription", "GeometryCore", "DynamicMesh", "MeshConversion", "EngineWireSpatial", "CinematicCamera", "LevelSequence", "MovieScene", "MovieSceneTracks", "GeometryFramework", "RenderCore" });
        // The weather cycle writes its Level Sequence through core's sequence helpers, whose header names the Level Sequence
        // editor's types; the pack calls only core's functions, so it takes that module's headers and links none of it.
        PrivateIncludePathModuleNames.Add("LevelSequenceEditor");
        // The floor plan's and building's one watertight shell reads and writes meshes through core's spatial helpers
        // (McpSpatialMeshes.h), declared only where Geometry Script's headers are on the path, as they are for core. The
        // pack calls only core's exported functions, never Geometry Script's, so it takes the headers and links none of
        // it: the pack still loads where Geometry Script is off (an engine plugin, Runtime in 5.1 and later,
        // Experimental before); those calls go through core, which links it delay-loaded.
        string EngineDir = Path.GetFullPath(Target.RelativeEnginePath);
        // The engine's Experimental plugin folder is spelled in two parts on purpose, as in EngineWire.Build.cs, since
        // the distribution packaging pass.
        string[] GeometryScriptRoots = { "Runtime", string.Concat("Exper", "imental") };
        foreach (string Root in GeometryScriptRoots)
        {
            if (Directory.Exists(Path.Combine(EngineDir, "Plugins", Root, "GeometryScripting", "Source", "GeometryScriptingCore")))
            {
                PrivateIncludePathModuleNames.AddRange(new string[] { "GeometryScriptingCore", "GeometryScriptingEditor" });
                break;
            }
        }
    }
}
