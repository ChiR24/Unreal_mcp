// Copyright (c) 2025 EngineWire Contributors

using UnrealBuildTool;

/**
 * Game feature plugins for the system_control game feature records, behind IMcpGameFeaturesProvider (EngineWire's
 * Public/McpGameFeaturesProvider.h). The Game Features subsystem has no reflected functions to reach, so its C++ is
 * linked here, in EngineWire's bridge plugin for it (EngineWireGameFeatures.uplugin lists GameFeatures), off by default:
 * enable_plugin GameFeatures turns it on with GameFeatures, and a project that never uses game features gets neither.
 */
public class EngineWireGameFeatures : ModuleRules
{
    public EngineWireGameFeatures(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateDependencyModuleNames.AddRange(new string[] {
            "Core", "CoreUObject", "Engine", "Json", "Projects", "EngineWire"
        });
        // The provider registers only where GameFeatureTypes.h exposes the state list.
        if (EngineWireFeatures.Detect(this, System.IO.Path.GetFullPath(Target.RelativeEnginePath), "GAME_FEATURES_PUBLIC_STATE"))
        {
            PrivateDependencyModuleNames.Add("GameFeatures");
        }
    }
}
