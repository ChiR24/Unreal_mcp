// Copyright (c) 2025 EngineWire Contributors

using System;
using System.IO;
using EpicGames.Core;
using UnrealBuildTool;

#pragma warning disable CS0436 // a rules class shared across files: see EngineWire.Build.cs

/**
 * The online sessions pack (v2 L3): manage_networking test_matchmaking, a matchmaking round run through the Online
 * Subsystem's session interface. That interface is C++ (IOnlineSession), not reachable by reflection, so the pack links
 * OnlineSubsystem and OnlineSubsystemUtils in a module of its own: the .uplugin never loads it by itself (LoadingPhase
 * None) and EngineWire's StartupModule loads it only where both plugins' modules load, as it loads EngineWirePCG. The
 * Online pack (EngineWireOnline) links neither, so it loads in every project.
 *
 * The plugins are linked where the target builds with them (the project turns them on, or the engine's descriptor is on
 * by default and the project leaves it so: EngineWirePluginState); otherwise the action refuses that sessions are not
 * built in.
 */
public class EngineWireOnlineSessions : ModuleRules
{
    public EngineWireOnlineSessions(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "..", "EngineWire", "Private"));
        PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "Private"));
        PrivateDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "Json", "Projects", "UnrealEd", "EngineWire" });
        string EngineDir = Path.GetFullPath(Target.RelativeEnginePath);
        ProjectDescriptor Project = Target.ProjectFile == null ? null : ProjectDescriptor.FromFile(Target.ProjectFile);
        bool bOss = EngineWirePluginState.Enabled(Project, EngineDir, "OnlineSubsystem") && EngineWirePluginState.Enabled(Project, EngineDir, "OnlineSubsystemUtils");
        if (bOss)
        {
            PrivateDependencyModuleNames.AddRange(new string[] { "OnlineSubsystem", "OnlineSubsystemUtils" });
        }
        PrivateDefinitions.Add(bOss ? "MCP_HAS_ONLINE_SESSIONS=1" : "MCP_HAS_ONLINE_SESSIONS=0");
    }
}
