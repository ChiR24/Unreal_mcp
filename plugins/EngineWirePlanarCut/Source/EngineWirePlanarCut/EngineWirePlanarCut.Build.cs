// Copyright (c) 2025 EngineWire Contributors

using System;
using System.IO;
using System.Linq;
using UnrealBuildTool;

/**
 * EngineWire's bridge to PlanarCut: the Voronoi cutting make_destructible uses (Public/McpPlanarCutBridge.h), which
 * links that plugin's module. A plugin of its own so that PlanarCut is a declared dependency (EngineWirePlanarCut.uplugin
 * lists it) and EngineWire itself links nothing it does not list; it is off by default, and enable_plugin PlanarCut
 * turns it on with PlanarCut. Where this engine's PlanarCut lacks the API the cutter is written against
 * (FeatureDetection.json), nothing is linked and no cutter is offered, so pieces are kept whole.
 */
public class EngineWirePlanarCut : ModuleRules
{
    public EngineWirePlanarCut(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "Chaos", "GeometryCore", "GeometryCollectionEngine", "EngineWire" });

        string EngineDir = Path.GetFullPath(Target.RelativeEnginePath);
        bool bLinked = Detect(EngineDir, "GC_STRUCTURE") && Detect(EngineDir, "PLANARCUT_API");
        if (bLinked)
        {
            PrivateDependencyModuleNames.AddRange(new string[] { "PlanarCut", "Voronoi" });
        }
        PrivateDefinitions.Add(bLinked ? "MCP_HAS_PLANAR_CUT=1" : "MCP_HAS_PLANAR_CUT=0");
        Console.WriteLine("EngineWirePlanarCut: PlanarCut " + (bLinked ? "linked" : "API absent from this engine (no cutter offered)"));
    }

    // A FeatureDetection.json row, as EngineWire.Build.cs's shared EngineWireFeatures reads it.
    private bool Detect(string EngineDir, string Name)
    {
        return EngineWireFeatures.Detect(this, EngineDir, Name);
    }
}
