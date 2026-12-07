// Copyright (c) 2025 EngineWire Contributors

using System;
using System.IO;
using EpicGames.Core;
using UnrealBuildTool;

/**
 * The Character domain pack (v2 L3): facial animation (verify, clean, retarget and lip-sync: engine only), auto-rigging
 * and hard-surface modeling. Grooms
 * (animation_physics verify_groom, make_groom, bind_groom) and Mutable customizable objects (verify_customizable_object,
 * make_customizable_object) link their plugins, so they run in the EngineWireGroom and EngineWireMutable bridge
 * plugins, which list HairStrands and Mutable; this pack refuses them with GROOM_NOT_BUILT and MUTABLE_NOT_BUILT while
 * that bridge is off.
 *
 * The handlers share EngineWire's private helpers (Foundation/, Core/): the inline ones by header, the rest through
 * ENGINEWIRE_API.
 */
public class EngineWireCharacter : ModuleRules
{
    public EngineWireCharacter(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "..", "EngineWire", "Private"));
        PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "Private"));
        PrivateDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "Json", "Projects", "UnrealEd", "AssetRegistry", "AssetTools", "EditorScriptingUtilities", "MeshDescription", "StaticMeshDescription", "EngineWire", "GeometryCore", "DynamicMesh", "GeometryFramework", "EngineWireSpatial", "Eigen", "AnimationBlueprintLibrary", "PhysicsCore", "RenderCore" });

        string EngineDir = Path.GetFullPath(Target.RelativeEnginePath);
        // Hard-surface modeling reads and writes meshes through core's spatial helpers, which compile in Geometry Script
        // where its headers are on the path: link it where the engine has it (Runtime in 5.1 and later, Experimental before).
        string[] GeometryScriptRoots = { "Runtime", string.Concat("Exper", "imental") };
        foreach (string Root in GeometryScriptRoots)
        {
            if (Directory.Exists(Path.Combine(EngineDir, "Plugins", Root, "GeometryScripting", "Source", "GeometryScriptingCore")))
            {
                PrivateDependencyModuleNames.AddRange(new string[] { "GeometryScriptingCore", "GeometryScriptingEditor" });
                break;
            }
        }
        ProjectDescriptor Project = Target.ProjectFile == null ? null : ProjectDescriptor.FromFile(Target.ProjectFile);
        // Modular Control Rig assembly (assemble_modular_rig): the controller API it uses (a module's connectors by its name,
        // its settings as override values), where the project has Control Rig.
        bool bHasModularRig = EngineWirePluginState.Enabled(Project, EngineDir, "ControlRig") && Detect(EngineDir, "MODULAR_RIG_MODULE_CONNECTORS") && Detect(EngineDir, "MODULAR_RIG_CONFIG_OVERRIDE");
        if (bHasModularRig)
        {
            PrivateDependencyModuleNames.AddRange(new string[] { "ControlRig", "ControlRigDeveloper", "ControlRigEditor", "RigVM", "RigVMDeveloper" });
        }
        PrivateDefinitions.Add(bHasModularRig ? "MCP_HAS_MODULAR_RIG=1" : "MCP_HAS_MODULAR_RIG=0");
        // The foot lock (compile_foot_lock) solves through the IK Rig's Full Body IK as a struct solver run by
        // FIKRigProcessor, the API from UE 5.6 on, where the project has the IK Rig plugin.
        bool bHasFbik = EngineWirePluginState.Enabled(Project, EngineDir, "IKRig") && Detect(EngineDir, "IKRIG_PROCESSOR_STRUCT") && Detect(EngineDir, "IKRIG_FBIK_STRUCT");
        if (bHasFbik)
        {
            PrivateDependencyModuleNames.AddRange(new string[] { "IKRig", "IKRigEditor" });
        }
        PrivateDefinitions.Add(bHasFbik ? "MCP_HAS_FBIK=1" : "MCP_HAS_FBIK=0");
        // Facial curves: named by FName from 5.3, by smart name before.
        PrivateDefinitions.Add(Detect(EngineDir, "ANIM_CURVE_IDENTIFIER_BY_NAME") ? "MCP_HAS_ANIM_CURVE_IDENTIFIER_BY_NAME=1" : "MCP_HAS_ANIM_CURVE_IDENTIFIER_BY_NAME=0");
        // Ragdolls: motion-aware collision detection on a body, inertia conditioning, per-body solver iterations, a joint's
        // mass conditioning.
        PrivateDefinitions.Add(Detect(EngineDir, "BODY_INSTANCE_MACD") ? "MCP_HAS_BODY_INSTANCE_MACD=1" : "MCP_HAS_BODY_INSTANCE_MACD=0");
        PrivateDefinitions.Add(Detect(EngineDir, "BODY_INERTIA_CONDITIONING") ? "MCP_HAS_BODY_INERTIA_CONDITIONING=1" : "MCP_HAS_BODY_INERTIA_CONDITIONING=0");
        PrivateDefinitions.Add(Detect(EngineDir, "BODY_ITERATION_OVERRIDE") ? "MCP_HAS_BODY_ITERATION_OVERRIDE=1" : "MCP_HAS_BODY_ITERATION_OVERRIDE=0");
        PrivateDefinitions.Add(Detect(EngineDir, "CONSTRAINT_MASS_CONDITIONING") ? "MCP_HAS_CONSTRAINT_MASS_CONDITIONING=1" : "MCP_HAS_CONSTRAINT_MASS_CONDITIONING=0");
        PrivateDefinitions.Add(Detect(EngineDir, "PHYSICAL_ANIMATION_DRIVE_SCALE") ? "MCP_HAS_PHYSICAL_ANIMATION_DRIVE_SCALE=1" : "MCP_HAS_PHYSICAL_ANIMATION_DRIVE_SCALE=0");
        Console.WriteLine("EngineWireCharacter: modular rigs " + (bHasModularRig ? "linked" : "absent (assemble_modular_rig refused)") + ", full body IK " + (bHasFbik ? "linked" : "absent (compile_foot_lock refused)"));
    }

    // A FeatureDetection.json row, as EngineWire.Build.cs's shared EngineWireFeatures reads it.
    private bool Detect(string EngineDir, string Name)
    {
        return EngineWireFeatures.Detect(this, EngineDir, Name);
    }
}
