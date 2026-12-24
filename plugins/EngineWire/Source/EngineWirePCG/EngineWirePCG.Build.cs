// Copyright (c) 2025 EngineWire Contributors

using System;
using System.IO;
using System.Linq;
using EpicGames.Core;
using UnrealBuildTool;

#pragma warning disable CS0436 // a rules class shared across files: see EngineWire.Build.cs

/**
 * The PCG domain pack: manage_pcg's handlers, linked against the PCG plugin in a module of their own, behind
 * IMcpDomainPack (EngineWire's Public/McpDomainPack.h).
 *
 * In the core module PCG had to be a real import wherever a PCG header reads exported data (MSVC cannot delay-load
 * data, LNK1194), so a prebuilt core module needed PCG present to load at all. Here PCG is linked plainly: the .uplugin
 * never loads this module by itself (LoadingPhase None) and EngineWire's StartupModule loads it only where the PCG
 * module loads, as it loads EngineWireGameFeatures.
 *
 * PCG support needs Helpers/PCGHelpers.h (FeatureDetection.json row PCG_API): an engine without it also lacks
 * UPCGNode::GetSettings, SetNodePosition and SetSubgraph. It is compiled where the target builds with PCG (the project
 * enables it, or the engine's PCG.uplugin is on by default and the project leaves it so; EngineWirePluginState in
 * EngineWire.Build.cs) or where the .uplugin requires it, since a target leaves out a plugin nothing enables; otherwise
 * the module registers nothing.
 */
public class EngineWirePCG : ModuleRules
{
    public EngineWirePCG(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        // The handlers share EngineWire's private helpers (Foundation/, Core/): the inline ones by header, the rest
        // through ENGINEWIRE_API.
        PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "..", "EngineWire", "Private"));
        PrivateDependencyModuleNames.AddRange(new string[] {
            "Core", "CoreUObject", "Engine", "Json", "UnrealEd", "AssetRegistry", "EditorSubsystem", "EditorScriptingUtilities", "Landscape", "RenderCore", "EngineWire"
        });

        string EngineDir = Path.GetFullPath(Target.RelativeEnginePath);
        ProjectDescriptor Project = Target.ProjectFile == null ? null : ProjectDescriptor.FromFile(Target.ProjectFile);
        PluginDescriptor Bridge = PluginDescriptor.FromFile(new FileReference(Path.GetFullPath(Path.Combine(ModuleDirectory, "..", "..", "EngineWire.uplugin"))));
        bool bEnabled = EngineWirePluginState.Enabled(Project, EngineDir, "PCG")
            || (Bridge.Plugins?.Any(Reference => string.Equals(Reference.Name, "PCG", StringComparison.OrdinalIgnoreCase) && Reference.bEnabled && !Reference.bOptional) ?? false);
        bool bHasPCG = bEnabled && Detect(EngineDir, "PCG_API");
        if (bHasPCG)
        {
            PrivateDependencyModuleNames.Add("PCG");
        }
        PrivateDefinitions.Add(bHasPCG ? "MCP_HAS_PCG=1" : "MCP_HAS_PCG=0");
        Console.WriteLine(string.Format("EngineWirePCG: PCG {0}", bHasPCG ? "linked" : "absent (the pack registers nothing)"));
    }

    // A FeatureDetection.json row, as EngineWire.Build.cs's shared EngineWireFeatures reads it.
    private bool Detect(string EngineDir, string Name)
    {
        return EngineWireFeatures.Detect(this, EngineDir, Name);
    }
}
