// Copyright (c) 2025 EngineWire Contributors

using System;
using System.IO;
using UnrealBuildTool;

/**
 * EngineWire beside Epic's own MCP server, behind IMcpEpicMcpProvider (EngineWire's Public/McpEpicMcpProvider.h).
 *
 * Epic ships the Toolset Registry and the Unreal MCP server (the ModelContextProtocol plugin) as Experimental plugins
 * from UE 5.8, off by default. This module links them where the engine has them: it reads the server's state and
 * registers EngineWire as a toolset in the registry. Neither exists on 5.0-5.7, so each is probed by the declarations
 * this module calls rather than assumed, and the module compiles to an empty shell without them. It is EngineWire's
 * bridge plugin for them (EngineWireEpicMcp.uplugin lists both, so EngineWire itself names neither), off by default:
 * enable_plugin ModelContextProtocol turns it on with Epic's plugin, and a project that never uses Epic's server gets
 * neither. Use Epic's Unreal MCP (bEnableEpicMcp) still decides at run time whether the toolset is registered.
 */
public class EngineWireEpicMcp : ModuleRules
{
    public EngineWireEpicMcp(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

        PrivateDependencyModuleNames.AddRange(new string[] {
            "Core", "CoreUObject", "Engine", "Json", "HTTP", "Projects", "DeveloperSettings", "UnrealEd", "EngineWire"
        });
        // EngineWire's private Core/Compatibility header (MCP_ON_POST_ENGINE_INIT): the bridge ships beside the EngineWire plugin.
        PrivateIncludePaths.Add(Path.Combine(PluginDirectory, "..", "EngineWire", "Source", "EngineWire", "Private"));

        string EngineDir = Path.GetFullPath(Target.RelativeEnginePath);
        // The API this module calls, by the declarations it needs, not by the plugins' folder names: a toolset subclass
        // (FToolset::ExecuteToolInternal) and the running server's port (FModelContextProtocolServer::GetServerPort).
        bool bHasRegistry = Target.bBuildEditor && HasMarker(EngineDir,
            "Plugins/Experimental/ToolsetRegistry/Source/ToolsetRegistry/Public/ToolsetRegistry/Toolset.h", "ExecuteToolInternal");
        bool bHasServer = bHasRegistry && HasMarker(EngineDir,
            "Plugins/Experimental/ModelContextProtocol/Source/ModelContextProtocol/Public/ModelContextProtocolServer.h", "GetServerPort")
            && HasMarker(EngineDir,
            "Plugins/Experimental/ModelContextProtocol/Source/ModelContextProtocolEngine/Public/ModelContextProtocolSettings.h", "GetServerPortNumber");
        PublicDefinitions.Add(bHasRegistry ? "MCP_EPIC_HAS_TOOLSET_REGISTRY=1" : "MCP_EPIC_HAS_TOOLSET_REGISTRY=0");
        PublicDefinitions.Add(bHasServer ? "MCP_EPIC_HAS_MCP_SERVER=1" : "MCP_EPIC_HAS_MCP_SERVER=0");
        if (bHasRegistry)
        {
            AddDelayLoaded(Target, "ToolsetRegistry");
        }
        if (bHasServer)
        {
            // The server's state is read only while its module is loaded: a project can enable the Toolset Registry alone.
            AddDelayLoaded(Target, "ModelContextProtocol");
            AddDelayLoaded(Target, "ModelContextProtocolEngine");
        }
        Console.WriteLine(string.Format("EngineWireEpicMcp: Toolset Registry {0}, Unreal MCP server {1}",
            bHasRegistry ? "found" : "absent", bHasServer ? "found" : "absent"));
    }

    private void AddDelayLoaded(ReadOnlyTargetRules Target, string ModuleName)
    {
        PrivateDependencyModuleNames.Add(ModuleName);
        // On Windows a static import would make the loader resolve the DLL before this module runs a line; delay-load
        // defers it to the first call, which IsModuleLoaded gates. Mac and Linux resolve libraries at load time.
        if (Target.Platform == UnrealTargetPlatform.Win64)
        {
            PublicDelayLoadDLLs.Add(string.Format("UnrealEditor-{0}.dll", ModuleName));
        }
    }

    private static bool HasMarker(string EngineDir, string RelativePath, string Marker)
    {
        try
        {
            string FilePath = Path.Combine(EngineDir, RelativePath);
            return File.Exists(FilePath) && File.ReadAllText(FilePath).Contains(Marker);
        }
        catch { return false; }
    }
}
