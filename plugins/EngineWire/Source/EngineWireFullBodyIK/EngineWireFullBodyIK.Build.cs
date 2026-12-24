// Copyright (c) 2025 EngineWire Contributors

using System;
using System.IO;
using EpicGames.Core;
using UnrealBuildTool;

#pragma warning disable CS0436 // a rules class shared across files: see EngineWire.Build.cs

/**
 * The Full Body IK solver: compile_foot_lock's solve (an IK Rig with the FBIK solver, run key by key through
 * FIKRigProcessor), linked against the IK Rig in a module of its own so the Character pack, which loads in every project,
 * links no IK Rig. The .uplugin never loads it by itself (LoadingPhase None); EngineWire's StartupModule loads it only
 * where the IKRig module loads, and it registers its solver (EngineWire's Public/McpRigSolvers.h) where the engine runs
 * the FBIK solver as a struct through FIKRigProcessor (UE 5.6 and later) and the target builds with the IK Rig;
 * otherwise it registers nothing and the pack refuses compile_foot_lock.
 */
public class EngineWireFullBodyIK : ModuleRules
{
    public EngineWireFullBodyIK(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "..", "EngineWire", "Private"));
        PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "Private"));
        PrivateDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "UnrealEd", "AssetRegistry", "EditorScriptingUtilities", "EngineWire" });

        string EngineDir = Path.GetFullPath(Target.RelativeEnginePath);
        ProjectDescriptor Project = Target.ProjectFile == null ? null : ProjectDescriptor.FromFile(Target.ProjectFile);
        bool bHasFbik = EngineWirePluginState.Enabled(Project, EngineDir, "IKRig") && Detect(EngineDir, "IKRIG_PROCESSOR_STRUCT") && Detect(EngineDir, "IKRIG_FBIK_STRUCT");
        if (bHasFbik)
        {
            // Slate and SlateCore with them: the IK Rig editor's headers declare widgets, whose inline constructors a
            // Windows link resolves in this module (seven unresolved externals without them).
            PrivateDependencyModuleNames.AddRange(new string[] { "IKRig", "IKRigEditor", "Slate", "SlateCore" });
        }
        PrivateDefinitions.Add(bHasFbik ? "MCP_HAS_FBIK=1" : "MCP_HAS_FBIK=0");
        Console.WriteLine("EngineWireFullBodyIK: full body IK " + (bHasFbik ? "linked" : "absent (compile_foot_lock refused)"));
    }

    // A FeatureDetection.json row, as EngineWire.Build.cs's shared EngineWireFeatures reads it.
    private bool Detect(string EngineDir, string Name)
    {
        return EngineWireFeatures.Detect(this, EngineDir, Name);
    }
}
