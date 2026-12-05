// Copyright (c) 2025 EngineWire Contributors

using System;
using System.IO;
using UnrealBuildTool;

/**
 * EngineWire's bridge to ChaosClothAsset and ChaosCloth: Chaos Cloth assets (animation_physics verify_cloth_asset,
 * make_cloth_asset) and cloth assets built by a Dataflow graph (verify_cloth_dataflow, make_cloth_dataflow), which link
 * those plugins' modules. The bridge is a plugin of its own so that the plugins are declared dependencies
 * (EngineWireCloth.uplugin lists them) and EngineWire itself links nothing it does not list; it is off by default, and
 * enable_plugin ChaosClothAsset turns it on with ChaosClothAsset. Where this engine's cloth assets or Dataflow lack the
 * API the handlers are written against (FeatureDetection.json), that part is not linked and its actions refuse with the
 * reason.
 *
 * The handlers share EngineWire's private helpers (Foundation/, Core/): the inline ones by header, the rest through
 * ENGINEWIRE_API.
 */
public class EngineWireCloth : ModuleRules
{
    public EngineWireCloth(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateIncludePaths.Add(Path.Combine(EngineWireModuleDirectory, "Private"));
        PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "Private"));
        PrivateDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "Json", "Projects", "UnrealEd", "AssetRegistry", "EditorScriptingUtilities", "AssetTools", "PhysicsCore", "Chaos", "ChaosCore", "GeometryCore", "GeometryCollectionEngine", "EngineWire", "RenderCore" });

        string EngineDir = Path.GetFullPath(Target.RelativeEnginePath);
        bool bCloth = Detect(EngineDir, "CHAOS_CLOTH_ASSET_API");
        if (bCloth)
        {
            PrivateDependencyModuleNames.AddRange(new string[] { "ChaosClothAsset", "ChaosClothAssetEngine", "ChaosCloth", "ClothingSystemRuntimeCommon", "MeshConversion", "MeshDescription", "StaticMeshDescription" });
        }
        PrivateDefinitions.Add(bCloth ? "MCP_HAS_CLOTH_ASSET=1" : "MCP_HAS_CLOTH_ASSET=0");
        // Compile against the engine's current include order, as the engine's own modules do, whatever order the host
        // project keeps. Under an older order ChaosClothAsset's CollectionClothFacade.h (5.6, 5.7) pulls in its own
        // deprecated ClothCollectionOptionalSchemas.h, which every including file then reports. The setting is a
        // ModuleRules property only from 5.1 on, so it is set by name.
        UseLatestIncludeOrder();
        // Dataflow cloth: cloth assets built by a Dataflow graph, on the Dataflow API whose context reports node logs.
        bool bDataflow = bCloth && Detect(EngineDir, "CLOTH_DATAFLOW_API");
        if (bDataflow)
        {
            PrivateDependencyModuleNames.AddRange(new string[] { "DataflowCore", "DataflowEngine" });
        }
        PrivateDefinitions.Add(bDataflow ? "MCP_HAS_CLOTH_DATAFLOW=1" : "MCP_HAS_CLOTH_DATAFLOW=0");
        Console.WriteLine(string.Format("EngineWireCloth: Chaos Cloth assets {0}, Dataflow cloth {1}", bCloth ? "linked" : "API absent from this engine (refused)",
            bDataflow ? "linked" : "API absent from this engine (refused)"));
    }

    private void UseLatestIncludeOrder()
    {
        System.Reflection.PropertyInfo Order = GetType().GetProperty("IncludeOrderVersion");
        if (Order == null || !Order.CanWrite) return;
        Type OrderType = Nullable.GetUnderlyingType(Order.PropertyType) ?? Order.PropertyType;
        Order.SetValue(this, Enum.Parse(OrderType, "Latest"));
    }

    // EngineWire's own module folder: the bridges ship beside the EngineWire plugin.
    private string EngineWireModuleDirectory => Path.Combine(PluginDirectory, "..", "EngineWire", "Source", "EngineWire");

    // A FeatureDetection.json row, read by EngineWire's one shared reader (EngineWire.Build.cs).
    private bool Detect(string EngineDir, string Name)
    {
        return EngineWireFeatures.Detect(this, EngineDir, Name);
    }
}
