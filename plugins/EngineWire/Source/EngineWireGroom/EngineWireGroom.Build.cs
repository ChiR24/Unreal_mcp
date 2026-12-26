// Copyright (c) 2025 EngineWire Contributors

using System.IO;
using UnrealBuildTool;

// HairStrandsCore registers shaders at PostConfigInit. The Character pack must load even when HairStrands never did.
public class EngineWireGroom : ModuleRules
{
    public EngineWireGroom(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "..", "EngineWire", "Private"));
        PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "Private"));
        PrivateDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "Json", "Projects", "UnrealEd", "AssetRegistry", "EditorScriptingUtilities", "AssetTools", "MeshDescription", "StaticMeshDescription", "EngineWire", "RenderCore" });

        string EngineDir = Path.GetFullPath(Target.RelativeEnginePath);
        bool bLinked = Detect(EngineDir, "GROOM_EDIT_API")
            && EngineWirePluginState.Brings(this, Target, "HairStrands", "HairStrandsCore");
        if (bLinked)
        {
            PrivateDependencyModuleNames.Add("HairStrandsCore");
        }
        PrivateDefinitions.Add(bLinked ? "MCP_HAS_GROOM=1" : "MCP_HAS_GROOM=0");
    }

    private bool Detect(string EngineDir, string Name)
    {
        return EngineWireFeatureTable.Detect(this, EngineDir, Name);
    }
}
