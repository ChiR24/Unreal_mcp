// Copyright (c) 2025 EngineWire Contributors

using System.IO;
using System.Linq;
using UnrealBuildTool;

/**
 * The Infra domain pack (v2 L3): platform and XR readiness (materials compiled per shader platform, as the cook does),
 * asset locks through the editor's source control provider, and build distribution (UBA, Horde).
 *
 * Its engine plugins are reached by reflection (class paths, reflected properties and functions), so this module links
 * none of them and loads in every project; each action names the plugins it needs (McpActionPack.h) and is refused with
 * <PLUGIN>_PLUGIN_NOT_ENABLED where one is off. The handlers share EngineWire's private helpers (Foundation/, Core/):
 * the inline ones by header, the rest through ENGINEWIRE_API.
 */
public class EngineWireInfra : ModuleRules
{
    public EngineWireInfra(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "..", "EngineWire", "Private"));
        PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "Private"));
        PrivateDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "Json", "Projects", "UnrealEd", "EditorSubsystem", "AssetRegistry", "AssetTools", "EditorScriptingUtilities", "EngineWire", "TargetPlatform", "RHI", "RenderCore", "HeadMountedDisplay", "EngineSettings", "UMG", "BlueprintGraph", "SourceControl", "XmlParser", "HTTP" });
        // The DistributedBuildInterface module (UBA, Horde) has its own rules from 5.1; 5.0 ships only its headers.
        string Engine = Path.GetFullPath(Target.RelativeEnginePath);
        // (Epic spells the file DistributedBuildInterface.build.cs, so the match ignores case for Linux and Mac.)
        string Module = Path.Combine(Engine, "Source", "Developer", "DistributedBuildInterface");
        if (Directory.Exists(Module) && Directory.GetFiles(Module).Any(Each => Path.GetFileName(Each).Equals("DistributedBuildInterface.Build.cs", System.StringComparison.OrdinalIgnoreCase)))
        {
            PrivateDependencyModuleNames.Add("DistributedBuildInterface");
        }
        else
        {
            PrivateIncludePaths.Add(Path.Combine(Module, "Public"));
        }
    }
}
