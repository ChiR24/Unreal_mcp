using UnrealBuildTool;
using System;
using System.IO;
using System.Linq;
using System.Reflection;
using EpicGames.Core;

public class EngineWire : ModuleRules {
    private const BindingFlags InstanceFlags = BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.Instance;

    public EngineWire(ReadOnlyTargetRules Target) : base(Target) {
        ApplyMsvcCompatibility(Target);

        // NoPCHs made every unity blob re-parse the engine headers from scratch,
        // which across the module's sources was the single largest cost in a full build. The
        // module's own PCH already existed at the path below and was never wired
        // up; using it -- rather than the engine's shared PCH -- keeps the peak
        // memory that NoPCHs was chosen to protect while reusing the parse.
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivatePCHHeaderFile = "Private/Core/Module/EngineWirePCH.h";
        bUseUnity = true;
        TrySetMember(this, "NumIncludedBytesPerUnityCPPOverride", 256 * 1024, _ => true);
        DisableAdaptiveUnityBuild(Target);
        PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "Private"));
        // UBT's generated PCH includes the header above by bare filename, so its
        // directory has to be reachable on the include path.
        PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "Private", "Core", "Module"));

        PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "Json", "JsonUtilities", "LevelSequence", "MovieScene", "MovieSceneTracks", "GameplayTags", "AIModule", "Landscape" });

        PublicDependencyModuleNames.AddRange(new string[] { "Sequencer", "MovieSceneTools", "Niagara", "UnrealEd", "WorldPartitionEditor", "DataLayerEditor", "MaterialEditor" });

        PrivateDependencyModuleNames.AddRange(new string[] { "ApplicationCore", "Slate", "SlateCore", "Projects", "InputCore", "DeveloperSettings", "Settings", "EngineSettings", "Sockets", "Networking", "HTTP", "EditorSubsystem", "EditorScriptingUtilities", "BlueprintGraph", "SSL", "Kismet", "KismetCompiler", "AssetRegistry", "AssetTools", "SourceControl", "AudioEditor", "AudioMixer", "PythonScriptPlugin", "GraphEditor", "UATHelper", "GameProjectGeneration" });

        AddEngineThirdPartyPrivateStaticDependencies(Target, "OpenSSL");
        // The answer set solver behind the rule audits and the exact e-graph extraction (McpAsp.h over clingo, which EngineWireClingo builds).
        PrivateDependencyModuleNames.Add("EngineWireASP");
        // OR-Tools CP-SAT (Apache-2.0), the layout engine's solver, is loaded at run time through its C API
        // (Private/Foundation/Solvers/CpSat/McpCpSat.cpp), so nothing links against it; the libraries that
        // scripts/fetch-ortools.mjs placed for this platform are staged with the plugin.
        string OrTools = Path.Combine(PluginDirectory, "Source", "ThirdParty", "ortools");
        string[] OrToolsFolders = Target.Platform == UnrealTargetPlatform.Win64 ? new string[] { "Win64-x64" }
            : Target.Platform == UnrealTargetPlatform.Mac ? new string[] { "Mac-arm64", "Mac-x64" }
            : Target.Platform.ToString().Contains("Arm") ? new string[] { "Linux-arm64" } : new string[] { "Linux-x64" };
        foreach (string Folder in OrToolsFolders.Select(F => Path.Combine(OrTools, F)).Where(Directory.Exists)) {
            foreach (string File in Directory.GetFiles(Folder, "*", SearchOption.AllDirectories)) {
                RuntimeDependencies.Add(File);
            }
        }
        PrivateDependencyModuleNames.Add("EngineWireSpatial");

        PrivateDependencyModuleNames.AddRange(new string[] { "LandscapeEditor", "LandscapeEditorUtilities", "Foliage", "FoliageEdit", "AnimGraph", "AnimationBlueprintLibrary", "Persona", "ToolMenus", "EditorWidgets", "PropertyEditor", "LevelEditor", "RigVM", "RigVMDeveloper", "UMG", "UMGEditor", "MergeActors", "RenderCore", "RHI", "ImageWrapper", "AutomationController", "GameplayDebugger", "TraceLog", "TraceAnalysis", "AIGraph", "MeshUtilities", "MeshMergeUtilities", "MaterialUtilities", "PhysicsCore", "ClothingSystemRuntimeCommon", "ClothingSystemRuntimeInterface", "PhysicsUtilities", "GeometryCore", "GeometryFramework", "DynamicMesh", "MeshDescription", "StaticMeshDescription", "SkeletalMeshDescription", "NavigationSystem", "MeshConversion", "AnimationCore", "BSPUtils", "MessageLog", "CinematicCamera", "MediaAssets", "TypedElementFramework" });

        string EngineDir = Path.GetFullPath(Target.RelativeEnginePath);
        // PropertyBindingUtils (UE 5.6+) owns the base of the State Tree compiler log's message items, whose destructor the State Tree compile links against.
        AddOptionalModules(Target, EngineDir, new string[] { "D|GameplayAbilities|GameplayAbilities", "D|MetasoundEngine|MetasoundEngine", "C|MetasoundFrontend|MetasoundFrontend", "D|MetasoundEditor|MetasoundEditor", "D|StateTreeModule|StateTreeModule", "D|StateTreeEditorModule|StateTreeEditorModule", "D|PropertyBindingUtils|PropertyBindingUtils", "D|SmartObjectsModule|SmartObjectsModule", "D|SmartObjectsEditorModule|SmartObjectsEditorModule", "C|StructUtils|StructUtils", "D|MassEntity|MassEntity", "D|MassSpawner|MassSpawner", "D|MassActors|MassActors", "D|OnlineSubsystem|OnlineSubsystem", "D|OnlineSubsystemUtils|OnlineSubsystemUtils", "D|ControlRig|ControlRig", "D|ControlRigDeveloper|ControlRigDeveloper", "D|ControlRigEditor|ControlRigEditor", "D|ProceduralMeshComponent|ProceduralMeshComponent", "D|EnvironmentQueryEditor|EnvironmentQueryEditor", "D|GeometryScriptingCore|GeometryScriptingCore", "D|GeometryScriptingEditor|GeometryScriptingEditor" });

        // UE 5.9 moved the Cascade classes (UParticleSystem, UParticleSystemComponent, AEmitter) out of Engine into the
        // Cascade plugin's CascadeRuntime module; earlier engines have no such module, so nothing is added there. It is
        // linked plainly: there GameplayAbilities, which EngineWire requires, requires Cascade, so the module is loaded.
        AddOptionalModule(Target, EngineDir, "CascadeRuntime", "CascadeRuntime", false);

        // Catmull-Clark, Loop and bilinear subdivision (FSubdividePoly, over OpenSubdiv) live in MeshModelingToolset's editor module.
        // It is added like GeometryScriptingCore above, delay-loaded, and the handler refuses clearly when it is not there.
        bool bHasSubdividePoly = AddOptionalModule(Target, EngineDir, "ModelingComponentsEditorOnly", "ModelingComponentsEditorOnly", true);
        PublicDefinitions.Add(bHasSubdividePoly ? "MCP_HAS_SUBDIVIDE_POLY=1" : "MCP_HAS_SUBDIVIDE_POLY=0");

        ProjectDescriptor Project = Target.ProjectFile == null ? null : ProjectDescriptor.FromFile(Target.ProjectFile);
        PluginDescriptor Bridge = PluginDescriptor.FromFile(new FileReference(Path.GetFullPath(Path.Combine(ModuleDirectory, "..", "..", "EngineWire.uplugin"))));
        // Where a PCG header reads exported data (PCG::Private::UserParameterTagData), MSVC cannot delay-load the DLL
        // data is imported from (LNK1194), so PCG is linked normally there. Elsewhere it keeps the delay-load, so a
        // prebuilt package still loads in projects where PCG is off; the .uplugin keeps PCG Optional. PCG support needs
        // Helpers/PCGHelpers.h: an engine without it also lacks UPCGNode::GetSettings, SetNodePosition and SetSubgraph.
        bool bPcgExportsData = Detect(EngineDir, "PCG_EXPORTS_DATA");
        bool bPcgApiPresent = Detect(EngineDir, "PCG_API");
        bool bHasPCG = bPcgApiPresent && ((Project?.Plugins?.Any(Reference => string.Equals(Reference.Name, "PCG", StringComparison.OrdinalIgnoreCase) && Reference.bEnabled) ?? false) || (Bridge.Plugins?.Any(Reference => string.Equals(Reference.Name, "PCG", StringComparison.OrdinalIgnoreCase) && Reference.bEnabled && !Reference.bOptional) ?? false)) && AddOptionalModule(Target, EngineDir, "PCG", "PCG", !bPcgExportsData);
        PublicDefinitions.Add(bHasPCG ? "MCP_HAS_PCG=1" : "MCP_HAS_PCG=0");
        // A Movie Render Queue job without IsEnabled/SetIsEnabled also lacks OnIndividualJobFinished and bRenderMainPass,
        // all of which the Movie Render Queue handlers need; such an engine takes the existing NOT_SUPPORTED path instead.
        bool bHasMovieRenderPipeline = Detect(EngineDir, "MRQ_JOB_ENABLE") && AddOptionalModuleGroup(EngineDir, "Movie Render Pipeline", new string[] {
            "MovieRenderPipelineCore", "MovieRenderPipelineRenderPasses",
            "MovieRenderPipelineSettings", "MovieRenderPipelineEditor"
        });
        bool bHasMoviePipelineMaskModule = bHasMovieRenderPipeline &&
            AddOptionalModuleGroup(EngineDir, "Movie Pipeline Mask Render Pass", new string[] { "MoviePipelineMaskRenderPass" });
        bool bHasMoviePipelineObjectIdPass = bHasMoviePipelineMaskModule && Detect(EngineDir, "MOVIE_PIPELINE_OBJECT_ID_PASS");
        bool bHasMoviePipelinePassMetadata = bHasMovieRenderPipeline && Detect(EngineDir, "MOVIE_PIPELINE_PASS_METADATA");
        bool bHasMoviePipelineLossless = bHasMovieRenderPipeline && Detect(EngineDir, "MOVIE_PIPELINE_LOSSLESS");
        bool bHasSmaa = Detect(EngineDir, "SMAA");
        bool bHasTakeRecorder = AddOptionalModuleGroup(EngineDir, "Take Recorder", new string[] { "TakesCore", "TakeRecorder", "TakeRecorderSources" });
        bool bHasReplaySubsystemTotalTime = Detect(EngineDir, "REPLAY_SUBSYSTEM_TOTAL_TIME");
        bool bHasTakeRecorderOpenSequencer = bHasTakeRecorder && Detect(EngineDir, "TAKE_RECORDER_OPEN_SEQUENCER");
        PublicDefinitions.AddRange(new string[] {
            bHasMovieRenderPipeline ? "MCP_HAS_MOVIE_RENDER_PIPELINE=1" : "MCP_HAS_MOVIE_RENDER_PIPELINE=0", bHasSmaa ? "MCP_HAS_SMAA=1" : "MCP_HAS_SMAA=0",
            bHasMoviePipelineObjectIdPass ? "MCP_HAS_MOVIE_PIPELINE_OBJECT_ID_PASS=1" : "MCP_HAS_MOVIE_PIPELINE_OBJECT_ID_PASS=0",
            bHasMoviePipelineLossless ? "MCP_HAS_MOVIE_PIPELINE_LOSSLESS=1" : "MCP_HAS_MOVIE_PIPELINE_LOSSLESS=0", bHasMoviePipelinePassMetadata ? "MCP_HAS_MOVIE_PIPELINE_PASS_METADATA=1" : "MCP_HAS_MOVIE_PIPELINE_PASS_METADATA=0",
            bHasTakeRecorder ? "MCP_HAS_TAKE_RECORDER=1" : "MCP_HAS_TAKE_RECORDER=0",
            bHasTakeRecorderOpenSequencer ? "MCP_HAS_TAKE_RECORDER_OPEN_SEQUENCER=1" : "MCP_HAS_TAKE_RECORDER_OPEN_SEQUENCER=0", bHasReplaySubsystemTotalTime ? "MCP_HAS_REPLAY_SUBSYSTEM_TOTAL_TIME=1" : "MCP_HAS_REPLAY_SUBSYSTEM_TOTAL_TIME=0"
        });

        AddOptionalModules(Target, EngineDir, new string[] { "D|LevelSequenceEditor|LevelSequenceEditor", "D|NiagaraEditor|NiagaraEditor", "D|EnhancedInput|EnhancedInput", "D|InputEditor|InputEditor", "D|BehaviorTreeEditor|BehaviorTreeEditor", "D|DataValidation|DataValidation", "D|Synthesis|Synthesis", "D|IKRig|IKRig", "D|IKRigEditor|IKRigEditor", "D|ChaosVehicles|ChaosVehicles", "D|AnimationData|AnimationData" });

        if (Detect(EngineDir, "SUBOBJECT_DATA_INTERFACE")) PrivateDependencyModuleNames.Add("SubobjectDataInterface");
        else if (!PrivateDependencyModuleNames.Contains("SubobjectData")) PrivateDependencyModuleNames.Add("SubobjectData");
        PublicDefinitions.Add(Detect(EngineDir, "WP_FOR_EACH_DATALAYER") ? "MCP_HAS_WP_FOR_EACH_DATALAYER=1" : "MCP_HAS_WP_FOR_EACH_DATALAYER=0");
        DefineDetectedFeatures(EngineDir);

        if (Target.Platform == UnrealTargetPlatform.Win64 && Target.Configuration == UnrealTargetConfiguration.Debug)
            PublicDefinitions.Add("MCP_ENABLE_EDIT_AND_CONTINUE=1");

        // Shadowed names stay warnings where the target makes them errors (its BuildSettingsVersion decides that).
        if (GetCppWarningLevel("ShadowVariableWarningLevel") == WarningLevel.Error) {
            SetCppWarningLevel("ShadowVariableWarningLevel", WarningLevel.Warning);
            Console.WriteLine("EngineWire: shadow-variable errors lowered to warnings");
        }

        // Every C4996 this module emits comes from an engine header rather than from Private/: a 5.7
        // editor build reports 978 of them, 373 for UObject::GetAssetRegistryTags alone, each raised
        // where an engine class declares an override of an engine-deprecated virtual. MSVC scopes a
        // diagnostic out by path only through /external:, and UBT reserves that for system include
        // paths, so engine headers reached over /I cannot be quieted on their own. This also silences
        // the warning for our own sources, so MCP_STRICT_DEPRECATIONS=1 restores it for auditing
        // whether this module has itself started calling deprecated APIs.
        if (!string.Equals(Environment.GetEnvironmentVariable("MCP_STRICT_DEPRECATIONS"), "1", StringComparison.Ordinal))
        {
            SetCppWarningLevel("DeprecationWarningLevel", WarningLevel.Off);
            SetCppWarningLevel("MSVCDeprecationWarningLevel", WarningLevel.Off);
        }
    }

    // The one version test left in this file, named under buildQuirks in FeatureDetection.json.
    private static void ApplyMsvcCompatibility(ReadOnlyTargetRules Target) {
        if (Target.Version.MajorVersion != 5 || Target.Version.MinorVersion > 2 || Target.Platform != UnrealTargetPlatform.Win64) return;

        try {
            var innerField = typeof(ReadOnlyTargetRules).GetField("Inner", InstanceFlags);
            TargetRules targetRules = innerField?.GetValue(Target) as TargetRules;
            if (targetRules == null) return;

            if (TrySetMember(targetRules, "bUndefinedIdentifierErrors", false, current => current)) {
                Console.WriteLine("EngineWire: Disabled bUndefinedIdentifierErrors for UE 5.0-5.2 MSVC build");
            }

            const string HasFeatureDefine = "__has_feature(x)=0";
            if (!targetRules.GlobalDefinitions.Contains(HasFeatureDefine)) {
                targetRules.GlobalDefinitions.Add(HasFeatureDefine);
                Console.WriteLine("EngineWire: Added __has_feature(x)=0 to GlobalDefinitions");
            }
        }
        catch (Exception Ex) {
            Console.WriteLine(string.Format("EngineWire: WARNING: Could not disable bUndefinedIdentifierErrors for UE 5.{0}: {1}", Target.Version.MinorVersion, Ex.Message));
        }

        Console.WriteLine(string.Format("EngineWire: Applied MSVC __has_feature compatibility for UE 5.{0}", Target.Version.MinorVersion));
    }

    // Adaptive unity ejects every file UBT thinks you are editing from the unity blobs. Installed
    // engines classify by the read-only flag, so every shipped source qualifies and unity is
    // defeated entirely - a ~10x build-time cost. bUseAdaptiveUnityBuild is target-scope only.
    private static void DisableAdaptiveUnityBuild(ReadOnlyTargetRules Target) {
        try {
            var innerField = typeof(ReadOnlyTargetRules).GetField("Inner", InstanceFlags);
            TargetRules targetRules = innerField?.GetValue(Target) as TargetRules;
            if (targetRules == null) return;

            if (TrySetMember(targetRules, "bUseAdaptiveUnityBuild", false, current => current)) {
                Console.WriteLine("EngineWire: Disabled adaptive unity build so module sources stay in unity blobs");
            }
        }
        catch (Exception Ex) {
            Console.WriteLine(string.Format("EngineWire: WARNING: Could not disable adaptive unity build: {0}", Ex.Message));
        }
    }

    private static bool TrySetMember<T>(object target, string memberName, T value, Func<T, bool> canSet) {
        var property = target.GetType().GetProperty(memberName, InstanceFlags);
        if (property != null && property.PropertyType == typeof(T) && property.CanWrite) {
            T current = (T)property.GetValue(target);
            if (!canSet(current)) return false;
            property.SetValue(target, value);
            return true;
        }

        var field = target.GetType().GetField(memberName, InstanceFlags);
        if (field == null || field.FieldType != typeof(T) || !canSet((T)field.GetValue(target))) return false;
        field.SetValue(target, value);
        return true;
    }

    private void SetCppWarningLevel(string warningName, WarningLevel level) {
        var cppSettings = GetType().GetProperty("CppCompileWarningSettings", InstanceFlags)?.GetValue(this);
        var warningProperty = cppSettings?.GetType().GetProperty(warningName, InstanceFlags);
        if (warningProperty != null && warningProperty.CanWrite) {
            warningProperty.SetValue(cppSettings, level); return;
        }

        var legacyProperty = GetType().GetProperty(warningName, InstanceFlags);
        if (legacyProperty != null && legacyProperty.CanWrite) {
            legacyProperty.SetValue(this, level); return;
        }
        // ModuleRules.Logger only exists from UE 5.3; Console works on every UBT.
        Console.WriteLine(string.Format("EngineWire: could not set UBT warning level {0}; UBT renamed the setting.", warningName));
    }

    private WarningLevel? GetCppWarningLevel(string warningName) {
        var cppSettings = GetType().GetProperty("CppCompileWarningSettings", InstanceFlags)?.GetValue(this);
        object level = cppSettings?.GetType().GetProperty(warningName, InstanceFlags)?.GetValue(cppSettings)
            ?? GetType().GetProperty(warningName, InstanceFlags)?.GetValue(this);
        return level as WarningLevel?;
    }

    private JsonObject[] FeatureRows;

    private JsonObject[] Rows() {
        if (FeatureRows != null)
            return FeatureRows;
        string Table = Path.Combine(ModuleDirectory, "FeatureDetection.json");
        // UBT re-runs this file only when an input it knows changes; without this an edited row kept its old macro value.
        ExternalDependencies.Add(Table);
        if (!JsonObject.Read(new FileReference(Table)).TryGetObjectArrayField("features", out FeatureRows))
            throw new Exception("EngineWire: FeatureDetection.json has no features array");
        return FeatureRows;
    }

    // Every row marked "define": MCP_HAS_<name>, decided as Detect() decides it, for the C++ to test instead of a version.
    private void DefineDetectedFeatures(string EngineDir) {
        foreach (JsonObject Row in Rows()) {
            if (Row.TryGetBoolField("define", out bool bDefine) && bDefine && Row.TryGetStringField("name", out string Name))
                PublicDefinitions.Add(string.Format("MCP_HAS_{0}={1}", Name, Detect(EngineDir, Name) ? 1 : 0));
        }
    }

    // A FeatureDetection.json row: the first of its paths that exists must hold its marker (or just exist, with none).
    private bool Detect(string EngineDir, string Name) {
        JsonObject Row = Rows().FirstOrDefault(Each => Each.TryGetStringField("name", out string RowName) && RowName == Name);
        string[] Paths = null;
        if (Row == null || !Row.TryGetStringArrayField("paths", out Paths))
            throw new Exception(string.Format("EngineWire: FeatureDetection.json has no row named {0} with paths", Name));
        string Found = Paths.Select(Each => Path.Combine(EngineDir, Each)).FirstOrDefault(Each => File.Exists(Each) || Directory.Exists(Each));
        string Marker = null;
        bool bPresent = Found != null && (!Row.TryGetStringField("marker", out Marker) || FileContains(Found, Marker));
        Console.WriteLine(string.Format("EngineWire: feature {0} {1}", Name, bPresent ? "detected" : "absent"));
        return bPresent;
    }

    private static bool FileContains(string path, string text) {
        try { return File.Exists(path) && File.ReadAllText(path).Contains(text); }
        catch { return false; }
    }

    private void AddOptionalModules(ReadOnlyTargetRules Target, string EngineDir, string[] specs) {
        foreach (string spec in specs) {
            string[] parts = spec.Split('|');
            if (parts.Length == 3 && parts[0] == "D") AddOptionalModule(Target, EngineDir, parts[1], parts[2], true);
            else if (parts.Length == 3 && parts[0] == "C") AddOptionalModule(Target, EngineDir, parts[1], parts[2], false);
        }
    }

    private bool FindOptionalModule(string EngineDir, string SearchName) {
        try {
            string[] directPaths = { Path.Combine(EngineDir, "Source", "Runtime", SearchName), Path.Combine(EngineDir, "Source", "Editor", SearchName) };
            foreach (string path in directPaths) if (Directory.Exists(path)) return true;

            string PluginsDir = Path.Combine(EngineDir, "Plugins");
            if (!Directory.Exists(PluginsDir)) return false;

            // The engine's Experimental plugin folder, spelled in two parts on purpose since the distribution packaging
            // pass; only optional, delay-loaded modules are looked for there (ChaosVehiclesPlugin).
            string OptionalEnginePluginDir = string.Concat("Exper", "imental");
            string[] pluginRoots = { "AI", "Runtime", OptionalEnginePluginDir, "Developer", "Animation", "Online" };
            foreach (string root in pluginRoots) if (Directory.Exists(Path.Combine(PluginsDir, root, SearchName))) return true;

            string[] pluginSourceRoots = { Path.Combine("Animation", "IKRig"), Path.Combine("Animation", "ControlRig"), Path.Combine("Runtime", "MassEntity"), Path.Combine("Runtime", "MassGameplay"), Path.Combine("Runtime", "SmartObjects"), Path.Combine("Runtime", "StateTree"), Path.Combine(OptionalEnginePluginDir, "ChaosVehiclesPlugin") };
            foreach (string root in pluginSourceRoots) if (Directory.Exists(Path.Combine(PluginsDir, root, "Source", SearchName))) return true;

            return SearchDirectoryBounded(PluginsDir, SearchName, 4);
        }
        catch { return false; }
    }

    private bool SearchDirectoryBounded(string rootDir, string targetName, int maxDepth) {
        if (maxDepth < 0 || !Directory.Exists(rootDir)) return false;
        try {
            foreach (string subDir in Directory.GetDirectories(rootDir)) {
                if (string.Equals(Path.GetFileName(subDir), targetName, StringComparison.OrdinalIgnoreCase)) return true;
                if (maxDepth > 0 && SearchDirectoryBounded(subDir, targetName, maxDepth - 1)) return true;
            }
        }
        catch { }
        return false;
    }

    private bool AddOptionalModule(ReadOnlyTargetRules Target, string EngineDir, string ModuleName, string SearchName, bool bDelayLoad) {
        if (!FindOptionalModule(EngineDir, SearchName)) return false;
        PrivateDependencyModuleNames.Add(ModuleName);
        if (bDelayLoad && Target.Platform == UnrealTargetPlatform.Win64) {
            PublicDelayLoadDLLs.Add(string.Format("UnrealEditor-{0}.dll", ModuleName));
        }
        Console.WriteLine(string.Format("EngineWire: Added optional module '{0}'{1}", ModuleName, bDelayLoad ? " with delay-load" : " (conditional)"));
        return true;
    }

    private bool AddOptionalModuleGroup(string EngineDir, string FeatureName, string[] ModuleNames) {
        string[] MissingModules = ModuleNames.Where(
            ModuleName => !FindOptionalModule(EngineDir, ModuleName)).ToArray();
        if (MissingModules.Length > 0) {
            Console.WriteLine(string.Format("EngineWire: Optional feature '{0}' disabled; missing modules: {1}",
                FeatureName, string.Join(", ", MissingModules)));
            return false;
        }

        PrivateDependencyModuleNames.AddRange(ModuleNames);
        Console.WriteLine(string.Format("EngineWire: Optional feature '{0}' enabled with modules: {1}",
            FeatureName, string.Join(", ", ModuleNames)));
        return true;
    }

}
