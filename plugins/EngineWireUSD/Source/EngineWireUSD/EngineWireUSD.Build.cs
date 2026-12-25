// Copyright (c) 2025 EngineWire Contributors

using System;
using System.IO;
using UnrealBuildTool;

/**
 * EngineWire's bridge to the OpenUSD SDK of the USDCore plugin: the OpenUSD reader and USD Stage driver, offered as
 * IMcpUsdBridge (EngineWire/Public/McpUsdBridge.h). OpenUSD's stages, layers and validators are C++ only and its headers
 * need RTTI, so they live in a module of their own that hands back plain data, and the World pack owns the manage_asset
 * actions (verify_usd, open_usd_stage, sync_usd_stage) and their replies. A plugin of its own so that USDCore is a
 * declared dependency (EngineWireUSD.uplugin lists it) and EngineWire itself turns no OpenUSD runtime on; it is off by
 * default, and enable_plugin USDCore turns it on with USDCore. The live stage is driven through IMcpUsdStageActor
 * (Public/McpUsdStageActor.h), offered by the EngineWireUSDStage bridge plugin, which lists this one and USDImporter.
 * Where the engine ships no OpenUSD SDK for this platform, nothing is linked and the World pack refuses the actions with
 * USD_NOT_BUILT.
 */
public class EngineWireUSD : ModuleRules
{
    public EngineWireUSD(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        bUseRTTI = true;  // OpenUSD's headers use typeid; this module therefore builds no JSON (the engine's is built without RTTI)
        PrivateIncludePaths.Add(Path.Combine(EngineWireModuleDirectory, "Private"));
        PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "Private"));
        PrivateDependencyModuleNames.AddRange(new string[] {
            "Core", "CoreUObject", "Engine", "Projects", "UnrealEd", "EngineWire", "MeshDescription", "StaticMeshDescription"
        });

        string EngineDir = Path.GetFullPath(Target.RelativeEnginePath);
        bool bHasUsd = Detect(EngineDir, "USD_SDK");
        if (bHasUsd)
        {
            PrivateDependencyModuleNames.AddRange(new string[] { "UnrealUSDWrapper", "USDUtilities", "USDClasses" });
            // OpenUSD's headers instantiate Boost.Python converters where the engine's OpenUSD is built on Boost (UE 5.5).
            if (Detect(EngineDir, "USD_SDK_NEEDS_BOOST")) PrivateDependencyModuleNames.Add("Boost");
            if (Detect(EngineDir, "USD_SDK_NEEDS_TBB")) PrivateDependencyModuleNames.Add("IntelTBB");
        }
        bool bHasValidation = bHasUsd && Detect(EngineDir, "USD_VALIDATION");
        PrivateDefinitions.Add(bHasUsd ? "MCP_HAS_USD=1" : "MCP_HAS_USD=0");
        PrivateDefinitions.Add(bHasValidation ? "MCP_HAS_USD_VALIDATION=1" : "MCP_HAS_USD_VALIDATION=0");
        PrivateDefinitions.Add(bHasUsd && Detect(EngineDir, "USD_STAGE_COMPOSITION_ERRORS") ? "MCP_HAS_USD_STAGE_COMPOSITION_ERRORS=1" : "MCP_HAS_USD_STAGE_COMPOSITION_ERRORS=0");
        Console.WriteLine(string.Format("EngineWireUSD: OpenUSD {0}, validators {1}", bHasUsd ? "linked" : "absent (no OpenUSD SDK for this platform: nothing offered)",
            bHasValidation ? "present" : "absent"));
    }

    // EngineWire's own module folder: the bridges ship beside the EngineWire plugin.
    private string EngineWireModuleDirectory => Path.Combine(PluginDirectory, "..", "EngineWire", "Source", "EngineWire");

    // A FeatureDetection.json row, as EngineWire.Build.cs's shared EngineWireFeatures reads it.
    private bool Detect(string EngineDir, string Name)
    {
        return EngineWireFeatures.Detect(this, EngineDir, Name);
    }
}
