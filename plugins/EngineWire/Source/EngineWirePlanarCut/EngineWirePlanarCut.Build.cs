// Copyright (c) 2025 EngineWire Contributors

using System.IO;
using UnrealBuildTool;

// Keep the cutter out of the always-loaded Physics pack. Only link through an existing modeling dependency.
public class EngineWirePlanarCut : ModuleRules
{
    public EngineWirePlanarCut(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "Chaos", "GeometryCore", "GeometryCollectionEngine", "EngineWire" });

        string EngineDir = Path.GetFullPath(Target.RelativeEnginePath);
        bool bLinked = Detect(EngineDir, "GC_STRUCTURE") && Detect(EngineDir, "PLANARCUT_API")
            && EngineWirePluginState.Brings(this, Target, "PlanarCut", "PlanarCut");
        if (bLinked)
        {
            PrivateDependencyModuleNames.AddRange(new string[] { "PlanarCut", "Voronoi" });
        }
        PrivateDefinitions.Add(bLinked ? "MCP_HAS_PLANAR_CUT=1" : "MCP_HAS_PLANAR_CUT=0");
    }

    private bool Detect(string EngineDir, string Name)
    {
        return EngineWireFeatureTable.Detect(this, EngineDir, Name);
    }
}
