// Copyright (c) 2025 EngineWire Contributors

using System.IO;
using UnrealBuildTool;

#pragma warning disable CS0436 // a rules class shared across files: see EngineWire.Build.cs

// Manifold v3.5.5 (guaranteed-manifold mesh booleans, Apache-2.0), built from its sources under ThirdParty/manifold. The
// module holds upstream code only (and its one-line module file), so it is built as upstream builds it
// (EngineWireVendoredModule in EngineWireClingo.Build.cs: exceptions, no unity, upstream's warnings off; Manifold uses no RTTI).
// Its public headers (include/manifold) are the C++ interface EngineWireSpatial wraps; MANIFOLD_API marks what this
// module exports (see ThirdParty/manifold/README.md).
public class EngineWireManifold : ModuleRules {
    public EngineWireManifold(ReadOnlyTargetRules Target) : base(Target) {
        EngineWireVendoredModule.Configure(this, false);
        PrivateDependencyModuleNames.Add("Core");

        PublicIncludePaths.Add(Path.Combine(ModuleDirectory, "ThirdParty", "manifold", "include"));
        // Serial build; EngineWire runs its own work in parallel around Manifold's calls.
        PrivateDefinitions.AddRange(new string[] { "MANIFOLD_PAR=-1", "MANIFOLD_BUILD_LIBRARY" });
        // Upstream uses the shared_ptr atomic free functions shared by C++17 and C++20.
        PrivateDefinitions.Add("_SILENCE_CXX20_OLD_SHARED_PTR_ATOMIC_SUPPORT_DEPRECATION_WARNING");
        // MANIFOLD_API is dllexport here and dllimport in its users on Windows, default visibility elsewhere; in a
        // monolithic build everything links into one binary, so it is empty.
        if (Target.LinkType != TargetLinkType.Monolithic) PublicDefinitions.Add("MANIFOLD_SHARED");
    }
}
