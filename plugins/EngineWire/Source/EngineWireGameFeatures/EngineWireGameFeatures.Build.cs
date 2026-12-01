// Copyright (c) 2025 EngineWire Contributors

using UnrealBuildTool;
using System.IO;
using System.Linq;
using EpicGames.Core;

/**
 * Game feature plugins for the system_control game feature records, behind IMcpGameFeaturesProvider (EngineWire's
 * Public/McpGameFeaturesProvider.h). The Game Features subsystem has no reflected functions to reach, so its C++ is
 * linked here, in a module of its own, as EngineWireFab links Fab. A project may leave the GameFeatures plugin off, so
 * the .uplugin never loads this module by itself (LoadingPhase None) and names GameFeatures as an optional dependency
 * that it does not turn on: EngineWire's StartupModule loads this module only where the GameFeatures module exists.
 * GameFeatures is linked only where the states this module reads are public (from 5.1).
 */
public class EngineWireGameFeatures : ModuleRules
{
    public EngineWireGameFeatures(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateDependencyModuleNames.AddRange(new string[] {
            "Core", "CoreUObject", "Engine", "Json", "Projects", "AssetTools", "EngineWire"
        });
        // Where the plugin states are private (5.0) this module registers nothing (MCP_HAS_GAME_FEATURES_PUBLIC_STATE),
        // so it links nothing of GameFeatures there. Linking it anyway made 5.0's UnrealBuildTool warn that EngineWire
        // does not list GameFeatures as a dependency: 5.0 does not count the optional reference the .uplugin holds.
        if (StatesArePublic(Path.GetFullPath(Target.RelativeEnginePath)))
        {
            PrivateDependencyModuleNames.Add("GameFeatures");
        }
    }

    // EngineWire's FeatureDetection.json row GAME_FEATURES_PUBLIC_STATE, decided as EngineWire.Build.cs decides it: the
    // first of its paths that exists holds its marker.
    private bool StatesArePublic(string EngineDir)
    {
        string Table = Path.Combine(ModuleDirectory, "..", "EngineWire", "FeatureDetection.json");
        ExternalDependencies.Add(Table);
        JsonObject[] Rows;
        JsonObject.Read(new FileReference(Table)).TryGetObjectArrayField("features", out Rows);
        JsonObject Row = Rows?.FirstOrDefault(Each => Each.TryGetStringField("name", out string Name) && Name == "GAME_FEATURES_PUBLIC_STATE");
        string[] Paths;
        string Marker;
        if (Row == null || !Row.TryGetStringArrayField("paths", out Paths) || !Row.TryGetStringField("marker", out Marker))
        {
            throw new BuildException("EngineWireGameFeatures: FeatureDetection.json has no GAME_FEATURES_PUBLIC_STATE row with paths and a marker");
        }
        string Found = Paths.Select(Each => Path.Combine(EngineDir, Each)).FirstOrDefault(File.Exists);
        return Found != null && File.ReadAllText(Found).Contains(Marker);
    }
}
