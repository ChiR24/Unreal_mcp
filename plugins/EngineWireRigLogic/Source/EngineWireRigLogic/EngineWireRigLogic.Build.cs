// Copyright (c) 2025 EngineWire Contributors

using System;
using System.IO;
using UnrealBuildTool;

/**
 * EngineWire's bridge to RigLogic and the MetaHuman SDK: MetaHuman DNA rig profiles pruned per LOD and their checks
 * (animation_physics compile_rig_profile, verify_rig_performance), which link RigLogic's RigLogicModule and RigLogicLib,
 * DNACalib's DNACalibModule, Live Link's remap asset (LiveLinkAnimationCore), MetaHuman core tech (its GUI-to-raw
 * controls and performance frame data) and the SDK's InterchangeDNA. The bridge is a plugin of its own so that RigLogic,
 * DNACalib, MetaHumanCoreTech and MetaHumanSDK are declared dependencies (EngineWireRigLogic.uplugin lists them) and
 * EngineWire itself links nothing it does not list. A MetaHuman Performance (MetaHuman Animator) is read through its
 * reflected API, so MetaHuman Animator stays a plugin of the project's choosing. It is off
 * by default, and enable_plugin RigLogic turns it on. Where this engine's RigLogic lacks the dedicated DNA asset the
 * handlers are written against (FeatureDetection.json RIGLOGIC_UDNA_ASSET), nothing is linked and the actions refuse
 * with the reason; where the SDK cannot build a skeletal mesh from a DNA (DNA_SKELETAL_MESH_IMPORT), only that step
 * refuses.
 *
 * The handlers share EngineWire's private helpers (Foundation/, Core/): the inline ones by header, the rest through
 * ENGINEWIRE_API.
 */
public class EngineWireRigLogic : ModuleRules
{
    public EngineWireRigLogic(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateIncludePaths.Add(Path.Combine(EngineWireModuleDirectory, "Private"));
        PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "Private"));
        PrivateDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "Json", "Projects", "UnrealEd", "AssetRegistry", "EditorScriptingUtilities", "AssetTools", "RenderCore", "EngineWire" });

        string EngineDir = Path.GetFullPath(Target.RelativeEnginePath);
        bool bLinked = Detect(EngineDir, "RIGLOGIC_UDNA_ASSET") && EngineWireFeatures.Supports(EngineDir, Target.Platform,
            "Animation/RigLogic/RigLogic.uplugin", "Animation/DNACalib/DNACalib.uplugin", "MetaHuman/MetaHumanCoreTechLib/MetaHumanCoreTech.uplugin");
        bool bImport = bLinked && Detect(EngineDir, "DNA_SKELETAL_MESH_IMPORT")
            && EngineWireFeatures.Supports(EngineDir, Target.Platform, "MetaHuman/MetaHumanSDK/MetaHumanSDK.uplugin");
        if (bLinked)
        {
            PrivateDependencyModuleNames.AddRange(new string[] { "RigLogicModule", "RigLogicLib", "DNACalibModule", "LiveLinkAnimationCore", "LiveLinkInterface", "MetaHumanCoreTech" });
        }
        if (bImport)
        {
            PrivateDependencyModuleNames.AddRange(new string[] { "InterchangeDNA", "MetaHumanSDKEditor" });
        }
        PrivateDefinitions.Add(bLinked ? "MCP_HAS_RIGLOGIC=1" : "MCP_HAS_RIGLOGIC=0");
        PrivateDefinitions.Add(bImport ? "MCP_HAS_DNA_IMPORT=1" : "MCP_HAS_DNA_IMPORT=0");
        Console.WriteLine("EngineWireRigLogic: RigLogic " + (bLinked ? "linked" : "DNA asset or required plugins unavailable for this target (its actions refused)") + (bImport ? ", DNA skeletal mesh import linked" : ""));
    }

    // EngineWire's own module folder: the bridges ship beside the EngineWire plugin.
    private string EngineWireModuleDirectory => Path.Combine(PluginDirectory, "..", "EngineWire", "Source", "EngineWire");

    // A FeatureDetection.json row, as EngineWire.Build.cs's shared EngineWireFeatures reads it.
    private bool Detect(string EngineDir, string Name)
    {
        return EngineWireFeatures.Detect(this, EngineDir, Name);
    }
}
