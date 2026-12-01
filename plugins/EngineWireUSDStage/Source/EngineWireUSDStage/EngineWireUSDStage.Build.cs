// Copyright (c) 2025 EngineWire Contributors

using System;
using System.IO;
using System.Linq;
using UnrealBuildTool;

/**
 * EngineWire's bridge to the USD Stage actor (IMcpUsdStageActor, EngineWireUSD's Public/McpUsdStageActor.h), which links
 * the USDImporter plugin's USDStage module. A plugin of its own so that USDImporter is a declared dependency
 * (EngineWireUSDStage.uplugin lists it, and the EngineWireUSD bridge plugin whose module it links) and EngineWire itself
 * links nothing it does not list; it is off by default, and enable_plugin USDImporter turns it on with USDImporter. Where the engine ships no OpenUSD SDK for this platform
 * (FeatureDetection.json), nothing is linked and no bridge is offered.
 */
public class EngineWireUSDStage : ModuleRules
{
    public EngineWireUSDStage(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        bUseRTTI = true;  // OpenUSD's headers use typeid, as in EngineWireUSD
        PrivateDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine" });

        bool bLinked = Detect(Path.GetFullPath(Target.RelativeEnginePath), "USD_SDK");
        if (bLinked)
        {
            // USDUtilities: the stage actor's header includes its conversion headers (USDSkeletalDataConversion.h on 5.5).
            PrivateDependencyModuleNames.AddRange(new string[] { "EngineWireUSD", "UnrealUSDWrapper", "USDClasses", "USDStage", "USDUtilities" });
        }
        PrivateDefinitions.Add(bLinked ? "MCP_HAS_USD_STAGE=1" : "MCP_HAS_USD_STAGE=0");
        Console.WriteLine("EngineWireUSDStage: USD Stage actor " + (bLinked ? "linked" : "absent (no OpenUSD SDK for this platform)"));
    }

    // A FeatureDetection.json row, as EngineWire.Build.cs's shared EngineWireFeatures reads it.
    private bool Detect(string EngineDir, string Name)
    {
        return EngineWireFeatures.Detect(this, EngineDir, Name);
    }
}
