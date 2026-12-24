// Copyright (c) 2025 EngineWire Contributors

using System;
using System.IO;
using EpicGames.Core;
using UnrealBuildTool;

#pragma warning disable CS0436 // a rules class shared across files: see EngineWire.Build.cs

/**
 * The modular rig solver: assemble_modular_rig's Control Rig half (the rig made from the mesh, its modules wired,
 * calibrated, proved and saved), linked against Control Rig in a module of its own so the Character pack, which loads in
 * every project, links no Control Rig. The .uplugin never loads it by itself (LoadingPhase None); EngineWire's
 * StartupModule loads it only where the ControlRig module loads, and it registers its solver (EngineWire's
 * Public/McpRigSolvers.h) where the engine has the modular rig controller's API (a module's connectors by its name, its
 * settings as override values) and the target builds with Control Rig; otherwise it registers nothing and the pack
 * refuses assemble_modular_rig.
 */
public class EngineWireModularRig : ModuleRules
{
    public EngineWireModularRig(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "..", "EngineWire", "Private"));
        PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "Private"));
        PrivateDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "Json", "UnrealEd", "AssetRegistry", "EditorScriptingUtilities", "RenderCore", "EngineWire" });

        string EngineDir = Path.GetFullPath(Target.RelativeEnginePath);
        ProjectDescriptor Project = Target.ProjectFile == null ? null : ProjectDescriptor.FromFile(Target.ProjectFile);
        bool bHasModularRig = EngineWirePluginState.Enabled(Project, EngineDir, "ControlRig") && Detect(EngineDir, "MODULAR_RIG_MODULE_CONNECTORS") && Detect(EngineDir, "MODULAR_RIG_CONFIG_OVERRIDE");
        if (bHasModularRig)
        {
            PrivateDependencyModuleNames.AddRange(new string[] { "ControlRig", "ControlRigDeveloper", "ControlRigEditor", "RigVM", "RigVMDeveloper" });
        }
        PrivateDefinitions.Add(bHasModularRig ? "MCP_HAS_MODULAR_RIG=1" : "MCP_HAS_MODULAR_RIG=0");
        Console.WriteLine("EngineWireModularRig: modular rigs " + (bHasModularRig ? "linked" : "absent (assemble_modular_rig refused)"));
    }

    // A FeatureDetection.json row, as EngineWire.Build.cs's shared EngineWireFeatures reads it.
    private bool Detect(string EngineDir, string Name)
    {
        return EngineWireFeatures.Detect(this, EngineDir, Name);
    }
}
