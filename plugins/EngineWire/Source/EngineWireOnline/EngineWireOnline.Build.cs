// Copyright (c) 2025 EngineWire Contributors

using System;
using System.IO;
using System.Linq;
using UnrealBuildTool;

/**
 * The Online domain pack (v2 L3): Iris replication, lag compensation and rollback, online services and matchmaking, LiveOps
 * remote config and hotfixes, UGC packs.
 * Iris's NetSerializer registry is linked where the engine has it (FeatureDetection.json IRIS_STRUCT_REGISTRY) and the
 * target compiles Iris in (bUseIris where the target rules have it, every target where they do not), so the Iris checks
 * judge structs with their own net serialization; elsewhere they skip that one check.
 *
 * Its engine plugins are reached by reflection (class paths, reflected properties and functions), so this module links
 * none of them and loads in every project; each action names the plugins it needs (McpActionPack.h) and is refused with
 * <PLUGIN>_PLUGIN_NOT_ENABLED where one is off. The handlers share EngineWire's private helpers (Foundation/, Core/):
 * the inline ones by header, the rest through ENGINEWIRE_API.
 */
public class EngineWireOnline : ModuleRules
{
    public EngineWireOnline(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "..", "EngineWire", "Private"));
        PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "Private"));
        PrivateDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "Json", "Projects", "UnrealEd", "EditorSubsystem", "AssetRegistry", "AssetTools", "EditorScriptingUtilities", "EngineWire", "NetCore", "PhysicsCore", "Chaos", "BlueprintGraph", "RenderCore" });
        // A generated EOS client encryption key is 32 bytes from the operating system's secure random source (RAND_bytes):
        // a GUID holds fewer random bits (122 in a version 4 one, 74 in the version 7 ones later engines make).
        AddEngineThirdPartyPrivateStaticDependencies(Target, "OpenSSL");
        // Where the target rules have bUseIris (a TargetRules member from 5.1 until the versions that compile Iris into
        // every target, read by name so the rules compile on all of them), Iris is compiled in only where the target sets
        // it: the IrisCore module can be on disk with Iris compiled out. Where they have none, Iris is compiled in exactly
        // where ModuleRules can set it up (SetupIrisSupport, absent on 5.0).
        System.Reflection.PropertyInfo UseIrisProperty = Target.GetType().GetProperty("bUseIris");
        System.Reflection.FieldInfo UseIrisField = Target.GetType().GetField("bUseIris");
        object UseIris = UseIrisProperty != null ? UseIrisProperty.GetValue(Target) : UseIrisField?.GetValue(Target);
        bool bWithIris = UseIrisProperty != null || UseIrisField != null
            ? UseIris is bool && (bool)UseIris
            : typeof(ModuleRules).GetMethods().Any(Method => Method.Name == "SetupIrisSupport");
        bool bStructCheck = false;
        if (bWithIris && Detect(Path.GetFullPath(Target.RelativeEnginePath), "IRIS_STRUCT_REGISTRY"))
        {
            // SetupIrisSupport arrived after 5.0, and later versions add optional parameters (bAddAsPublicDependency):
            // reach it by name and leave every parameter after the target at its default, so the rules compile on every 5.x.
            System.Reflection.MethodInfo Setup = typeof(ModuleRules).GetMethods().FirstOrDefault(Method => Method.Name == "SetupIrisSupport");
            if (Setup != null)
            {
                object[] Arguments = Setup.GetParameters().Select(Parameter => Parameter.ParameterType == typeof(ReadOnlyTargetRules) ? (object)Target : Parameter.DefaultValue).ToArray();
                Setup.Invoke(this, Arguments);
            }
            // The struct checks call IrisCore's exports, so they are built only where SetupIrisSupport linked it.
            bStructCheck = PublicDependencyModuleNames.Contains("IrisCore") || PrivateDependencyModuleNames.Contains("IrisCore");
        }
        PrivateDefinitions.Add(bWithIris ? "MCP_WITH_IRIS=1" : "MCP_WITH_IRIS=0");
        PrivateDefinitions.Add(bStructCheck ? "MCP_IRIS_STRUCT_CHECK=1" : "MCP_IRIS_STRUCT_CHECK=0");
        // Matchmaking runs on the OnlineSubsystem and OnlineSubsystemUtils plugins (on by default, optional dependencies of
        // EngineWire): linked unless the project turns OnlineSubsystem off.
        ProjectDescriptor Project = Target.ProjectFile == null ? null : ProjectDescriptor.FromFile(Target.ProjectFile);
        bool bOssOff = Project?.Plugins?.Any(Reference => string.Equals(Reference.Name, "OnlineSubsystem", StringComparison.OrdinalIgnoreCase) && !Reference.bEnabled) ?? false;
        bool bOss = !bOssOff && Directory.Exists(Path.Combine(Path.GetFullPath(Target.RelativeEnginePath), "Plugins", "Online", "OnlineSubsystem"));
        if (bOss)
        {
            PrivateDependencyModuleNames.AddRange(new string[] { "OnlineSubsystem", "OnlineSubsystemUtils" });
        }
        PrivateDefinitions.Add(bOss ? "MCP_HAS_ONLINE_SESSIONS=1" : "MCP_HAS_ONLINE_SESSIONS=0");
    }

    // A FeatureDetection.json row, as EngineWire.Build.cs's shared EngineWireFeatures reads it.
    private bool Detect(string EngineDir, string Name)
    {
        return EngineWireFeatures.Detect(this, EngineDir, Name);
    }
}
