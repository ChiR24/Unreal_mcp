// Copyright (c) 2025 EngineWire Contributors

using UnrealBuildTool;

// The answer set solver behind the playable generator and the rule audits: McpAsp.h over clingo's C interface. clingo
// itself is built in EngineWireClingo, the module of its upstream sources; this one holds EngineWire's wrapper only and
// builds with the engine's defaults. The C interface reports every failure by return value, so this module needs no
// exceptions or RTTI; the rest of the plugin sees only McpAsp.h, which carries no clingo type.
public class EngineWireASP : ModuleRules {
    public EngineWireASP(ReadOnlyTargetRules Target) : base(Target) {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PublicDependencyModuleNames.Add("Core");
        PrivateDependencyModuleNames.Add("EngineWireClingo");
    }
}
