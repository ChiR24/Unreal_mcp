// Copyright (c) 2025 EngineWire Contributors

using System.IO;
using UnrealBuildTool;

// The spatial core: guaranteed-manifold mesh booleans (Manifold, built in EngineWireManifold, the module of its upstream
// sources), fast winding numbers, topology checks and the repair to manifold. This module holds EngineWire's own code
// and builds with the engine's default warnings. It enables C++ exceptions because Manifold reports failures (an
// allocation that fails, among them) by throwing: Private/Core catches them where it calls Manifold, and every function
// of McpSpatialCore.h catches whatever is left, so none unwinds into a module built without exceptions. The rest of
// the plugin sees only McpSpatialCore.h, which carries no Manifold type.
public class EngineWireSpatial : ModuleRules {
    public EngineWireSpatial(ReadOnlyTargetRules Target) : base(Target) {
        // Private/Core is plain C++ that includes no engine header, so no engine PCH is forced into it.
        PCHUsage = PCHUsageMode.NoPCHs;
        bEnableExceptions = true;
        PublicDependencyModuleNames.Add("Core");
        PrivateDependencyModuleNames.Add("EngineWireManifold");
        PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "Private", "Core"));
    }
}
