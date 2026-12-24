// Copyright (c) 2025 EngineWire Contributors

using System;
using System.IO;
using System.Reflection;
using UnrealBuildTool;

#pragma warning disable CS0436 // a rules class shared across files: see EngineWire.Build.cs

// clingo 5.8.3 (Potassco, MIT), built from its sources under ThirdParty/clingo. The module holds upstream code only (and
// its one-line module file), so it is built as upstream builds it (EngineWireVendoredModule below: exceptions, RTTI,
// no unity, upstream's warnings off). Its users see clingo's C interface (libclingo/clingo.h), whose calls report
// failure by return value, so no exception leaves the module. EngineWireASP wraps it.
public class EngineWireClingo : ModuleRules {
    public EngineWireClingo(ReadOnlyTargetRules Target) : base(Target) {
        EngineWireVendoredModule.Configure(this, true);
        PrivateDependencyModuleNames.Add("Core");

        string Clingo = Path.Combine(ModuleDirectory, "ThirdParty", "clingo");
        PublicIncludePaths.Add(Path.Combine(Clingo, "libclingo"));
        foreach (string Dir in new string[] { "config", "clasp/libpotassco", "clasp", "libreify", "libgringo", "libgringo/src",
                                              "libgringo/gen/src", "third_party/ordered-map/include",
                                              "third_party/hopscotch-map/include",
                                              "third_party/optional/include", "third_party/variant/include", "third_party/wide-integer" }) {
            PrivateIncludePaths.Add(Path.Combine(Clingo, Dir));
        }
        PrivateDefinitions.AddRange(new string[] { "CLINGO_MAP_TYPE=0", "CLINGO_BUILD_LIBRARY" });
        // clingo.h exports its C interface from this module (dllexport here and dllimport in its users on Windows,
        // default visibility elsewhere); in a monolithic build everything links into one binary, so it names no linkage.
        if (Target.LinkType == TargetLinkType.Monolithic) PublicDefinitions.Add("CLINGO_NO_VISIBILITY");
    }
}

// The build of a module that holds only vendored upstream sources (this one and EngineWireManifold, which shares the
// class: a plugin's rules files compile into one assembly), as Unreal builds third-party code from source: C++
// exceptions on (the libraries throw), RTTI where the library needs it, no PCH and no unity files (upstream sources
// repeat file-static names and include no engine header), and the engine's warnings that upstream code raises (shadowed
// names, macros tested while undefined, code after a return) off. Those settings are made only here, so every module
// of EngineWire's own code builds with the engine's default warnings. The warning settings moved into
// CppCompileWarningSettings in 5.5, so each is set where this engine has it.
public static class EngineWireVendoredModule {
    public static void Configure(ModuleRules Rules, bool bUseRtti) {
        Rules.PCHUsage = ModuleRules.PCHUsageMode.NoPCHs;
        Rules.bUseUnity = false;
        Rules.bEnableExceptions = true;
        Rules.bUseRTTI = bUseRtti;
        // Both upstream libraries read environment variables through the standard getenv API.
        Rules.PrivateDefinitions.Add("_CRT_SECURE_NO_WARNINGS");
        foreach (string Name in new string[] { "ShadowVariableWarningLevel", "UndefinedIdentifierWarningLevel", "UnreachableCodeWarningLevel" }) {
            SetWhereFound(Rules, Name, Enum.Parse(typeof(WarningLevel), "Off"));
        }
        SetWhereFound(Rules, "bEnableUndefinedIdentifierWarnings", false);
    }

    private static void SetWhereFound(ModuleRules Rules, string Name, object Value) {
        const BindingFlags Flags = BindingFlags.Public | BindingFlags.Instance;
        PropertyInfo Settings = Rules.GetType().GetProperty("CppCompileWarningSettings", Flags);
        foreach (object Owner in new object[] { Settings != null ? Settings.GetValue(Rules) : null, Rules }) {
            if (Owner == null) continue;
            PropertyInfo Property = Owner.GetType().GetProperty(Name, Flags);
            FieldInfo Field = Owner.GetType().GetField(Name, Flags);
            if (Property != null && Property.CanWrite && Property.PropertyType == Value.GetType()) { Property.SetValue(Owner, Value); return; }
            if (Field != null && Field.FieldType == Value.GetType()) { Field.SetValue(Owner, Value); return; }
        }
    }
}
