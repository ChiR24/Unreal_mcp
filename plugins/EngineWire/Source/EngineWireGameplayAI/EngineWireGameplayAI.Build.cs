// Copyright (c) 2025 EngineWire Contributors

using System;
using System.IO;
using System.Linq;
using UnrealBuildTool;

#pragma warning disable CS0436 // a rules class shared across files: see EngineWire.Build.cs

/**
 * The GameplayAI domain pack (v2 L3): flow fields, traversal, crowd schedules on smart objects, vehicle racing lines, neural network runtimes and bot playtests.
 *
 * Its engine plugins are reached by reflection (class paths, reflected properties and functions), so this module links
 * none of them and loads in every project; each action names the plugins it needs (McpActionPack.h) and is refused with
 * <PLUGIN>_PLUGIN_NOT_ENABLED where one is off. The handlers share EngineWire's private helpers (Foundation/, Core/):
 * the inline ones by header, the rest through ENGINEWIRE_API.
 */
public class EngineWireGameplayAI : ModuleRules
{
    public EngineWireGameplayAI(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "..", "EngineWire", "Private"));
        PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "Private"));
        PrivateDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "Json", "Projects", "UnrealEd", "EditorSubsystem", "AssetRegistry", "AssetTools", "EditorScriptingUtilities", "EngineWire", "NavigationSystem", "AIModule", "Landscape", "GameplayTags", "BlueprintGraph", "EngineWireASP", "InputCore", "RenderCore" });
        // IGameplayTagsEditorModule is reached through its module interface (virtual calls), so only its header is needed.
        PrivateIncludePathModuleNames.Add("GameplayTagsEditor");
        // verify_nne_model links the engine's NNE module (its runtime interfaces are C++ only). An engine without the
        // interfaces it calls answers that action with UNSUPPORTED_VERSION; the pack's other actions do not need it.
        string EngineDir = Path.GetFullPath(Target.RelativeEnginePath);
        bool bHasNne = Detect(EngineDir, "NNE_API");
        if (bHasNne)
        {
            PrivateDependencyModuleNames.Add("NNE");
        }
        PrivateDefinitions.Add(bHasNne ? "MCP_HAS_NNE=1" : "MCP_HAS_NNE=0");
        // Squad tactics author Behavior Trees through core's McpBTPrivate.h, which uses the editor's graph classes only
        // where the engine exports them (MCP_HAS_BEHAVIOR_TREE_GRAPH_EXPORTED, set by EngineWire from the same row).
        if (Detect(EngineDir, "BEHAVIOR_TREE_GRAPH_EXPORTED"))
        {
            PrivateDependencyModuleNames.AddRange(new string[] { "AIGraph", "BehaviorTreeEditor" });
        }
        Console.WriteLine(string.Format("EngineWireGameplayAI: NNE {0}", bHasNne ? "linked" : "absent (verify_nne_model answers UNSUPPORTED_VERSION)"));
    }

    // A FeatureDetection.json row, as EngineWire.Build.cs's shared EngineWireFeatures reads it.
    private bool Detect(string EngineDir, string Name)
    {
        return EngineWireFeatures.Detect(this, EngineDir, Name);
    }
}
