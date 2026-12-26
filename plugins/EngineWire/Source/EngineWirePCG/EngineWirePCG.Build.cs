// Copyright (c) 2025 EngineWire Contributors

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using EpicGames.Core;
using UnrealBuildTool;

/**
 * The PCG domain pack: manage_pcg's handlers, linked against the PCG plugin in a module of their own, behind
 * IMcpDomainPack (EngineWire's Public/McpDomainPack.h).
 *
 * In the core module PCG had to be a real import wherever a PCG header reads exported data (MSVC cannot delay-load
 * data, LNK1194), so a prebuilt core module needed PCG present to load at all. Here PCG is linked plainly: the .uplugin
 * never loads this module by itself (LoadingPhase None) and EngineWire's StartupModule loads it only where the PCG
 * module loads, as it does for other optional packs.
 *
 * PCG support needs Helpers/PCGHelpers.h (FeatureDetection.json row PCG_API): an engine without it also lacks
 * UPCGNode::GetSettings, SetNodePosition and SetSubgraph. It is compiled where the target builds with PCG (the project
 * enables it, or the engine's PCG.uplugin is on by default and the project leaves it so; EngineWirePluginState below)
 * or where the .uplugin requires it, since a target leaves out a plugin nothing enables; otherwise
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
        return EngineWireFeatureTable.Detect(this, EngineDir, Name);
    }
}

// Shared by EngineWire's optional modules, whose Build.cs files are in the same rules assembly.
internal static class EngineWirePluginState {
    private static readonly System.Collections.Generic.Dictionary<string, bool> DefaultOn = new System.Collections.Generic.Dictionary<string, bool>();

    public static bool Enabled(ProjectDescriptor Project, string EngineDir, string Name) {
        PluginReferenceDescriptor Reference = Project?.Plugins?.FirstOrDefault(Each => string.Equals(Each.Name, Name, StringComparison.OrdinalIgnoreCase));
        if (Reference != null) return Reference.bEnabled;
        object bDisabled = Project?.GetType().GetField("DisableEnginePluginsByDefault")?.GetValue(Project);
        if (bDisabled is bool && (bool)bDisabled) return false;
        // The engine plugin's own descriptor: Engine/Plugins/**/<Name>.uplugin with "EnabledByDefault": true.
        string Key = EngineDir + "|" + Name.ToLowerInvariant();
        if (!DefaultOn.ContainsKey(Key)) {
            string PluginsDir = Path.Combine(EngineDir, "Plugins");
            string Descriptor = Directory.Exists(PluginsDir) ? Directory.EnumerateFiles(PluginsDir, Name + ".uplugin", SearchOption.AllDirectories).FirstOrDefault() : null;
            bool bValue;
            DefaultOn[Key] = Descriptor != null && JsonObject.Read(new FileReference(Descriptor)).TryGetBoolField("EnabledByDefault", out bValue) && bValue;
        }
        return DefaultOn[Key];
    }

    // Use UBT's own descriptors (including platform extensions) and target filters. In some engines FilterPlugins
    // returns PluginInfo directly, in others a set of versions with a ChoiceVersion.
    private static PluginInfo Selected(object Entry) => Entry as PluginInfo
        ?? Entry.GetType().GetProperty("ChoiceVersion")?.GetValue(Entry) as PluginInfo;

    public static bool Brings(ModuleRules Rules, ReadOnlyTargetRules Target, string Name, string Module) {
        var Same = StringComparer.OrdinalIgnoreCase;
        var Project = Target.ProjectFile == null ? null : ProjectDescriptor.FromFile(Target.ProjectFile);
        var Engine = new DirectoryReference(Path.GetFullPath(Target.RelativeEnginePath));
        var Available = Plugins.ReadAvailablePlugins(Engine, Target.ProjectFile?.Directory, Project?.AdditionalPluginDirectories);
        var ByName = Plugins.FilterPlugins(Available).Cast<object>().Select(Selected).Where(P => P != null)
            .ToDictionary(P => P.Name, Same);
        var File = new FileReference(Path.Combine(Rules.PluginDirectory, "EngineWire.uplugin"));
        if (!ByName.TryGetValue("EngineWire", out PluginInfo Own) || !Own.File.Equals(File))
            Own = new PluginInfo(File, PluginType.External); // BuildPlugin can supply the staged plugin separately
        if (!ByName.TryGetValue(Name, out PluginInfo Provider) || !Provider.Descriptor.SupportsTargetPlatform(Target.Platform)) return false;
        Rules.ExternalDependencies.Add(Provider.File.FullName);
        var Required = Provider.Descriptor.Modules?.FirstOrDefault(M => Same.Equals(M.Name, Module));
        if (Required == null || !Compiles(Required, Target)) return false;

        // A custom editor target can explicitly enable and declare an internal dependency even if its engine
        // has no descriptor chain. Neither a header nor a project enable alone declares a plugin dependency.
        var Internal = typeof(ReadOnlyTargetRules).GetProperty("InternalPluginDependencies")?.GetValue(Target) as IEnumerable<string>;
        if (Target.EnablePlugins.Contains(Name, Same) && Internal != null && Internal.Contains(Name, Same)) return true;

        var Ignore = typeof(ReadOnlyTargetRules).GetMethod("ShouldIgnorePluginDependency", new[] { typeof(PluginInfo), typeof(PluginReferenceDescriptor) });
        var Seen = new HashSet<string>(Same);
        var Pending = new Queue<PluginInfo>();
        Pending.Enqueue(Own);
        while (Pending.Count != 0) {
            var Parent = Pending.Dequeue();
            if (!Seen.Add(Parent.Name)) continue;
            Rules.ExternalDependencies.Add(Parent.File.FullName);
            if (Parent.Descriptor.Plugins == null) continue;
            foreach (var Ref in Parent.Descriptor.Plugins) {
                if (!Ref.bEnabled || !Ref.IsEnabledForPlatform(Target.Platform) || !Ref.IsEnabledForTarget(Target.Type)
                    || !Ref.IsEnabledForTargetConfiguration(Target.Configuration) || !Ref.IsSupportedTargetPlatform(Target.Platform)
                    || !ByName.TryGetValue(Ref.Name, out PluginInfo Child) || !Child.Descriptor.SupportsTargetPlatform(Target.Platform)
                    || (Ignore != null && (bool)Ignore.Invoke(Target, new object[] { Parent, Ref }))) continue;
                if (Same.Equals(Child.Name, Name)) return true;
                Pending.Enqueue(Child);
            }
        }
        Console.WriteLine("{0}: no target dependency on {1}; adapter disabled. See docs/editor-plugin-extension.md for explicit opt-in.", Rules.Name, Name);
        return false;
    }

    // The architecture argument was added after the original six-argument module predicate.
    private static bool Compiles(ModuleDescriptor Module, ReadOnlyTargetRules Target) {
        var Args = new List<object> { Target.Platform, Target.Configuration, Target.Name, Target.Type, Target.bBuildDeveloperTools, Target.bBuildRequiresCookedData };
        var Test = typeof(ModuleDescriptor).GetMethods().FirstOrDefault(M => M.Name == "IsCompiledInConfiguration"
            && (M.GetParameters().Length == 6 || M.GetParameters().Length == 7) && !M.GetParameters().Any(P => P.IsOut));
        if (Test == null) return false;
        if (Test.GetParameters().Length == 7) Args.Add(typeof(ReadOnlyTargetRules).GetProperty("Architectures")?.GetValue(Target));
        return (bool)Test.Invoke(Module, Args.ToArray());
    }
}
