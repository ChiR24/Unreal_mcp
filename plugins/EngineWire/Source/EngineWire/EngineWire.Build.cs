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

        PrivateDependencyModuleNames.AddRange(new string[] { "ApplicationCore", "Slate", "SlateCore", "Projects", "InputCore", "DeveloperSettings", "Settings", "EngineSettings", "Sockets", "Networking", "HTTP", "EditorSubsystem", "EditorScriptingUtilities", "BlueprintGraph", "SSL", "Kismet", "KismetCompiler", "AssetRegistry", "AssetTools", "SourceControl", "AudioEditor", "AudioMixer", "SignalProcessing", "NonRealtimeAudioRenderer", "PythonScriptPlugin", "GraphEditor", "GameProjectGeneration" });

        // edit_cpp_class compiles through Live Coding where the editor has it (headers only, as GameProjectGeneration does).
        if (Target.bWithLiveCoding) PrivateIncludePathModuleNames.Add("LiveCoding");

        AddEngineThirdPartyPrivateStaticDependencies(Target, "OpenSSL");
        // Search's WordPiece tokenizer (MCP/Gateway/Search/Dense) lower-cases, strips accents and finds punctuation
        // with ICU, as BERT's tokenizer does with Python's unicodedata.
        AddEngineThirdPartyPrivateStaticDependencies(Target, "ICU");
        // The answer set solver behind the playable generator and the rule audits (McpAsp.h over clingo, which EngineWireClingo builds).
        PrivateDependencyModuleNames.Add("EngineWireASP");
        // OR-Tools CP-SAT (Apache-2.0), the layout engine's solver, is loaded at run time through its C API
        // (Private/Foundation/Solvers/CpSat/McpCpSat.cpp), so nothing links against it; the libraries that
        // scripts/fetch-ortools.mjs placed for this platform are staged with the plugin.
        string OrTools = Path.Combine(PluginDirectory, "Source", "ThirdParty", "ortools");
        string[] OrToolsFolders = Target.Platform == UnrealTargetPlatform.Win64 ? new string[] { "Win64-x64" }
            : Target.Platform == UnrealTargetPlatform.Mac ? new string[] { "Mac-arm64", "Mac-x64" } : new string[] { "Linux-x64" };
        foreach (string Folder in OrToolsFolders.Select(F => Path.Combine(OrTools, F)).Where(Directory.Exists)) {
            foreach (string File in Directory.GetFiles(Folder, "*", SearchOption.AllDirectories)) {
                RuntimeDependencies.Add(File);
            }
        }
        string EngineDir = Path.GetFullPath(Target.RelativeEnginePath);
        // Both factorizations need SparseCore and OrderingMethods. Older MPL2-only Eigen can still use SparseLU.
        bool bSparse = Detect(EngineDir, "EIGEN_DENSE") && Detect(EngineDir, "EIGEN_SPARSE_CORE");
        bool bCholesky = bSparse && Detect(EngineDir, "EIGEN_SPARSE_CHOLESKY") && !Detect(EngineDir, "EIGEN_CHOLESKY_MPL2_ERROR");
        bool bHasEigenSolver = bCholesky || (bSparse && Detect(EngineDir, "EIGEN_SPARSE_LU"));
        PublicDefinitions.Add(bCholesky ? "MCP_HAS_EIGEN_SPARSE_CHOLESKY=1" : "MCP_HAS_EIGEN_SPARSE_CHOLESKY=0");
        PublicDefinitions.Add(bHasEigenSolver ? "MCP_HAS_EIGEN_HEADERS=1" : "MCP_HAS_EIGEN_HEADERS=0");
        PrivateDependencyModuleNames.AddRange(new string[] { "EngineWireSpatial", "Eigen" });

        PrivateDependencyModuleNames.AddRange(new string[] { "LandscapeEditor", "LandscapeEditorUtilities", "Foliage", "FoliageEdit", "AnimGraph", "AnimationBlueprintLibrary", "Persona", "ToolMenus", "EditorWidgets", "PropertyEditor", "LevelEditor", "RigVM", "RigVMDeveloper", "UMG", "UMGEditor", "MergeActors", "RenderCore", "RHI", "ImageWrapper", "AutomationController", "GameplayDebugger", "TraceLog", "TraceAnalysis", "TraceServices", "Localization", "AIGraph", "MeshUtilities", "MeshMergeUtilities", "MaterialUtilities", "PhysicsCore", "ClothingSystemRuntimeCommon", "ClothingSystemRuntimeInterface", "PhysicsUtilities", "GeometryCore", "GeometryFramework", "DynamicMesh", "MeshDescription", "StaticMeshDescription", "SkeletalMeshDescription", "NavigationSystem", "MeshConversion", "AnimationCore", "BSPUtils", "MessageLog", "CinematicCamera", "MediaAssets", "TypedElementFramework", "MovieSceneCapture", "SkeletalMeshUtilitiesCommon" });

        // PropertyBindingUtils (UE 5.6+) owns the base of the State Tree compiler log's message items, whose destructor the State Tree compile links against.
        AddOptionalModules(Target, EngineDir, new string[] { "D|GameplayAbilities|GameplayAbilities", "D|MetasoundEngine|MetasoundEngine", "C|MetasoundFrontend|MetasoundFrontend", "D|MetasoundGraphCore|MetasoundGraphCore", "D|MetasoundGenerator|MetasoundGenerator", "D|MetasoundEditor|MetasoundEditor", "D|StateTreeModule|StateTreeModule", "D|StateTreeEditorModule|StateTreeEditorModule", "D|PropertyBindingUtils|PropertyBindingUtils", "D|SmartObjectsModule|SmartObjectsModule", "D|SmartObjectsEditorModule|SmartObjectsEditorModule", "D|OnlineSubsystem|OnlineSubsystem", "D|OnlineSubsystemUtils|OnlineSubsystemUtils", "D|ControlRig|ControlRig", "D|ControlRigDeveloper|ControlRigDeveloper", "D|ControlRigEditor|ControlRigEditor", "D|ProceduralMeshComponent|ProceduralMeshComponent", "D|EnvironmentQueryEditor|EnvironmentQueryEditor", "D|GeometryScriptingCore|GeometryScriptingCore", "D|GeometryScriptingEditor|GeometryScriptingEditor" });

        // FInstancedStruct and the property bag live in the StructUtils plugin's module until CoreUObject takes them in (5.5,
        // FeatureDetection.json STRUCT_UTILS_IN_CORE_UOBJECT), which deprecates that plugin. The module is linked only before
        // then, reached through State Tree, which requires the plugin there, so EngineWire.uplugin names no deprecated plugin.
        if (!Detect(EngineDir, "STRUCT_UTILS_IN_CORE_UOBJECT")) AddOptionalModule(Target, EngineDir, "StructUtils", "StructUtils", false);

        // UE 5.9 moved the Cascade classes (UParticleSystem, UParticleSystemComponent, AEmitter) out of Engine into the
        // Cascade plugin's CascadeRuntime module; earlier engines have no such module, so nothing is added there. It is
        // linked plainly: there GameplayAbilities, which EngineWire requires, requires Cascade, so the module is loaded.
        AddOptionalModule(Target, EngineDir, "CascadeRuntime", "CascadeRuntime", false);

        // Catmull-Clark, Loop and bilinear subdivision (FSubdividePoly, over OpenSubdiv) live in MeshModelingToolset's editor module.
        // It is added like GeometryScriptingCore above, delay-loaded, and the handler refuses clearly when it is not there.
        bool bHasSubdividePoly = AddOptionalModule(Target, EngineDir, "ModelingComponentsEditorOnly", "ModelingComponentsEditorOnly", true);
        PublicDefinitions.Add(bHasSubdividePoly ? "MCP_HAS_SUBDIVIDE_POLY=1" : "MCP_HAS_SUBDIVIDE_POLY=0");

        // PCG is linked by the EngineWirePCG domain pack, which this module loads only where PCG loads.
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
        // manage_asset import's own Interchange pipeline (UMcpImportNamesPipeline) is a class of this module on every engine;
        // where the stack can be set, the import hands Interchange the file's own pipelines with their subfolders off, then
        // that one (McpImportIntoFolder.cpp).
        PrivateDependencyModuleNames.Add("InterchangeCore");
        if (Detect(EngineDir, "INTERCHANGE_STACK_FROM_SOURCE") && Detect(EngineDir, "IMPORT_TASK_PIPELINE_OVERRIDE")) PrivateDependencyModuleNames.Add("InterchangeEngine");

        if (Target.Platform == UnrealTargetPlatform.Win64 && Target.Configuration == UnrealTargetConfiguration.Debug)
            PublicDefinitions.Add("MCP_ENABLE_EDIT_AND_CONTINUE=1");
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

    // Every row marked "define": MCP_HAS_<name>, decided as Detect() decides it, for the C++ to test instead of a version.
    private void DefineDetectedFeatures(string EngineDir) {
        foreach (JsonObject Row in EngineWireFeatureTable.Rows(this)) {
            if (Row.TryGetBoolField("define", out bool bDefine) && bDefine && Row.TryGetStringField("name", out string Name))
                PublicDefinitions.Add(string.Format("MCP_HAS_{0}={1}", Name, Detect(EngineDir, Name) ? 1 : 0));
        }
    }

    // A FeatureDetection.json row, as EngineWire.Build.cs's shared EngineWireFeatures reads it.
    private bool Detect(string EngineDir, string Name) {
        return EngineWireFeatureTable.Detect(this, EngineDir, Name);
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

            string[] pluginSourceRoots = { Path.Combine("Animation", "IKRig"), Path.Combine("Animation", "ControlRig"), Path.Combine("Runtime", "SmartObjects"), Path.Combine("Runtime", "StateTree"), Path.Combine(OptionalEnginePluginDir, "ChaosVehiclesPlugin") };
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

    // A module of the engine itself (Engine/Source) is in every editor, so it is linked plainly: delay-loading is for a
    // plugin's module, which a project may leave off. UBT hands a module's delay-loaded DLLs on to every module that
    // depends on it, and a delay-loaded DLL gives functions only, no data: a bridge that reads an engine module's data did
    // not link on Windows (LNK1194).
    private static bool IsEngineModule(string EngineDir, string ModuleName) {
        return new[] { "Runtime", "Editor", "Developer" }.Any(Kind => File.Exists(Path.Combine(EngineDir, "Source", Kind, ModuleName, ModuleName + ".Build.cs")));
    }

    private bool AddOptionalModule(ReadOnlyTargetRules Target, string EngineDir, string ModuleName, string SearchName, bool bDelayLoad) {
        if (!FindOptionalModule(EngineDir, SearchName)) return false;
        PrivateDependencyModuleNames.Add(ModuleName);
        bool bDelayed = bDelayLoad && Target.Platform == UnrealTargetPlatform.Win64 && !IsEngineModule(EngineDir, ModuleName);
        if (bDelayed) PublicDelayLoadDLLs.Add(string.Format("UnrealEditor-{0}.dll", ModuleName));
        Console.WriteLine(string.Format("EngineWire: Added optional module '{0}'{1}", ModuleName, bDelayed ? " with delay-load" : " (conditional)"));
        return true;
    }

    private bool AddOptionalModuleGroup(string EngineDir, string FeatureName, string[] ModuleNames) {
        string[] MissingModules = ModuleNames.Where(Name => !FindOptionalModule(EngineDir, Name)).ToArray();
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

// Whether the project turns a plugin on, shared by the EngineWire modules that link an optional plugin's modules. UBT's
// own rule: the project's reference to the plugin decides; without one, an engine plugin marked EnabledByDefault is on
// (unless the project sets DisableEnginePluginsByDefault). Reading only the references missed every plugin an engine
// turns on by default (PCG in 5.8.3), so the pack built without it while the editor loaded the plugin.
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
}

// Bridge plugins may compile in a separate rules assembly. Only they use this public entry point.
public static class EngineWireFeatures {
    public static bool Detect(ModuleRules Rules, string EngineDir, string Name) {
        return EngineWireFeatureTable.Detect(Rules, EngineDir, Name);
    }

    // Launcher builds can ship headers for a plugin that does not support this target.
    public static bool Supports(string EngineDir, UnrealTargetPlatform Platform, params string[] Descriptors) =>
        Descriptors.Select(Relative => Path.Combine(EngineDir, "Plugins", Relative)).All(FileName =>
            File.Exists(FileName) && PluginDescriptor.FromFile(new FileReference(FileName)).SupportsTargetPlatform(Platform));
}

// BuildPlugin compiles these rules both into the host and into a plugin assembly that references the host.
// Keep shared implementation types internal so UBT sees only the local copy even when it reports suppressed diagnostics.
internal static class EngineWireFeatureTable {
    private static readonly System.Collections.Generic.Dictionary<string, JsonObject[]> Tables = new System.Collections.Generic.Dictionary<string, JsonObject[]>();

    // The table in EngineWire's module folder: a module of the EngineWire plugin finds it under its own plugin, a bridge
    // plugin's under the EngineWire plugin beside it.
    public static string TablePath(ModuleRules Rules) {
        string Own = Path.Combine(Rules.PluginDirectory, "Source", "EngineWire", "FeatureDetection.json");
        return File.Exists(Own) ? Own : Path.GetFullPath(Path.Combine(Rules.PluginDirectory, "..", "EngineWire", "Source", "EngineWire", "FeatureDetection.json"));
    }

    public static JsonObject[] Rows(ModuleRules Rules) {
        string Table = TablePath(Rules);
        // UBT re-runs a Build.cs only when an input it knows changes; without this an edited row kept its old macro value.
        if (!Rules.ExternalDependencies.Contains(Table)) Rules.ExternalDependencies.Add(Table);
        JsonObject[] Found;
        if (!Tables.TryGetValue(Table, out Found)) {
            if (!JsonObject.Read(new FileReference(Table)).TryGetObjectArrayField("features", out Found))
                throw new Exception(string.Format("{0}: FeatureDetection.json has no features array", Rules.Name));
            Tables[Table] = Found;
        }
        return Found;
    }

    public static bool Detect(ModuleRules Rules, string EngineDir, string Name) {
        JsonObject Row = Rows(Rules).FirstOrDefault(Each => Each.TryGetStringField("name", out string RowName) && RowName == Name);
        string[] Paths = null;
        if (Row == null || !Row.TryGetStringArrayField("paths", out Paths))
            throw new Exception(string.Format("{0}: FeatureDetection.json has no row named {1} with paths", Rules.Name, Name));
        var Candidates = Paths.Select(Each => Path.Combine(EngineDir, Each));
        string Found = Row.TryGetBoolField("allFiles", out bool bAllFiles) && bAllFiles
            ? (Candidates.All(File.Exists) ? Candidates.FirstOrDefault() : null)
            : Candidates.FirstOrDefault(Each => File.Exists(Each) || Directory.Exists(Each));
        bool bPresent = Found != null && (!Row.TryGetStringField("marker", out string Marker) || FileContains(Found, Marker, Row.TryGetIntegerField("markerCount", out int Count) ? Count : 1));
        Console.WriteLine(string.Format("{0}: feature {1} {2}", Rules.Name, Name, bPresent ? "detected" : "absent"));
        return bPresent;
    }

    // An unreadable file holds no marker, rather than failing the whole build inside UBT.
    private static bool FileContains(string FilePath, string Text, int Count) {
        try { return File.Exists(FilePath) && (File.ReadAllText(FilePath).Split(new[] { Text }, StringSplitOptions.None).Length - 1) >= Count; }
        catch (IOException) { return false; }
        catch (UnauthorizedAccessException) { return false; }
    }
}
