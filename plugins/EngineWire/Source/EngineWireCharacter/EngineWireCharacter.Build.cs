// Copyright (c) 2025 EngineWire Contributors

using System.IO;
using UnrealBuildTool;

/**
 * The Character domain pack (v2 L3): facial animation (verify, clean, retarget and lip-sync: engine only). Grooms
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
        PrivateDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "Json", "Projects", "UnrealEd", "AssetRegistry", "AssetTools", "EditorScriptingUtilities", "MeshDescription", "StaticMeshDescription", "EngineWire", "RenderCore" });

        string EngineDir = Path.GetFullPath(Target.RelativeEnginePath);
        // Facial curves: named by FName from 5.3, by smart name before.
        PrivateDefinitions.Add(Detect(EngineDir, "ANIM_CURVE_IDENTIFIER_BY_NAME") ? "MCP_HAS_ANIM_CURVE_IDENTIFIER_BY_NAME=1" : "MCP_HAS_ANIM_CURVE_IDENTIFIER_BY_NAME=0");
    }

    // A FeatureDetection.json row, as EngineWire.Build.cs's shared EngineWireFeatures reads it.
    private bool Detect(string EngineDir, string Name)
    {
        return EngineWireFeatures.Detect(this, EngineDir, Name);
    }
}
