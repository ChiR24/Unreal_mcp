// Copyright (c) 2025 EngineWire Contributors

using System.IO;
using UnrealBuildTool;

#pragma warning disable CS0436 // a rules class shared across files: see EngineWire.Build.cs

/**
 * The Character domain pack (v2 L3): facial animation (verify, clean, retarget and lip-sync: engine only), auto-rigging
 * and hard-surface modeling. The modular rig assembly and the foot lock's Full Body IK link Control Rig and the IK Rig,
 * so their engine half is in the EngineWireModularRig and EngineWireFullBodyIK modules (Public/McpRigSolvers.h). Grooms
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
        // Hard-surface modeling, sculpting and baking read and write meshes through core's spatial helpers, declared where
        // Geometry Script's headers are on the path: the pack takes those headers where the engine has the plugin (Runtime
        // in 5.1 and later, Experimental before) and links none of it, since core makes every Geometry Script call (the
        // engine boolean too), so the pack loads where the plugin is off and those actions refuse GEOMETRYSCRIPTING_PLUGIN_NOT_ENABLED.
        string[] GeometryScriptRoots = { "Runtime", string.Concat("Exper", "imental") };
        foreach (string Root in GeometryScriptRoots)
        {
            if (Directory.Exists(Path.Combine(EngineDir, "Plugins", Root, "GeometryScripting", "Source", "GeometryScriptingCore")))
            {
                PrivateIncludePathModuleNames.AddRange(new string[] { "GeometryScriptingCore", "GeometryScriptingEditor" });
                break;
            }
        }
        // Modular Control Rig assembly and the foot lock's Full Body IK link Control Rig and the IK Rig, so they are built in
        // the EngineWireModularRig and EngineWireFullBodyIK modules, loaded only where those plugins load; this pack
        // reaches them through McpRigSolvers.h and links neither plugin.

        // Facial curves: named by FName from 5.3, by smart name before.
        PrivateDefinitions.Add(Detect(EngineDir, "ANIM_CURVE_IDENTIFIER_BY_NAME") ? "MCP_HAS_ANIM_CURVE_IDENTIFIER_BY_NAME=1" : "MCP_HAS_ANIM_CURVE_IDENTIFIER_BY_NAME=0");
        // Ragdolls: motion-aware collision detection on a body, inertia conditioning, per-body solver iterations, a joint's
        // mass conditioning.
        PrivateDefinitions.Add(Detect(EngineDir, "BODY_INSTANCE_MACD") ? "MCP_HAS_BODY_INSTANCE_MACD=1" : "MCP_HAS_BODY_INSTANCE_MACD=0");
        PrivateDefinitions.Add(Detect(EngineDir, "BODY_INERTIA_CONDITIONING") ? "MCP_HAS_BODY_INERTIA_CONDITIONING=1" : "MCP_HAS_BODY_INERTIA_CONDITIONING=0");
        PrivateDefinitions.Add(Detect(EngineDir, "BODY_ITERATION_OVERRIDE") ? "MCP_HAS_BODY_ITERATION_OVERRIDE=1" : "MCP_HAS_BODY_ITERATION_OVERRIDE=0");
        PrivateDefinitions.Add(Detect(EngineDir, "CONSTRAINT_MASS_CONDITIONING") ? "MCP_HAS_CONSTRAINT_MASS_CONDITIONING=1" : "MCP_HAS_CONSTRAINT_MASS_CONDITIONING=0");
        PrivateDefinitions.Add(Detect(EngineDir, "PHYSICAL_ANIMATION_DRIVE_SCALE") ? "MCP_HAS_PHYSICAL_ANIMATION_DRIVE_SCALE=1" : "MCP_HAS_PHYSICAL_ANIMATION_DRIVE_SCALE=0");
    }

    // A FeatureDetection.json row, as EngineWire.Build.cs's shared EngineWireFeatures reads it.
    private bool Detect(string EngineDir, string Name)
    {
        return EngineWireFeatures.Detect(this, EngineDir, Name);
    }
}
