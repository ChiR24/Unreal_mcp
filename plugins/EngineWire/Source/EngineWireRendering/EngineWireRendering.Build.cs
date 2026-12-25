// Copyright (c) 2025 EngineWire Contributors

using System;
using System.IO;
using System.Linq;
using EpicGames.Core;
using UnrealBuildTool;

/**
 * The Rendering domain pack, engine only: vertex animation textures (a skeletal animation baked for a static
 * mesh, as Houdini and AnimToTexture do), and sparse volume textures (the OpenVDB, EmberGen and Houdini volume target)
 * and the Heterogeneous Volumes that play them, and upscaling (TSR, TAA, and the DLSS, FSR and XeSS plugins found by the
 * console variables they register, so none is linked); the sparse volume actions are built where the engine builds a
 * volume from dense voxels and keeps its page topology (FeatureDetection.json SPARSE_VOLUME_DENSE_BUILD and
 * SPARSE_VOLUME_TOPOLOGY), and are refused with SPARSE_VOLUME_NOT_BUILT otherwise. A bake poses its sequence on the
 * mesh's own reference skeleton where the pose API takes a mesh (ANIM_POSE_ON_MESH), on the skeleton asset's otherwise.
 *
 * It also compiles and audits lighting moods, volumetric lighting and juice (game feel: Niagara bursts it authors through
 * the Niagara editor, camera shakes, and the sound it hears through the audio mixer), so it links Niagara, which
 * EngineWire.uplugin requires, and the audio mixer.
 *
 * The handlers share EngineWire's private helpers (Foundation/, Core/): the inline ones by header, the rest through
 * ENGINEWIRE_API.
 */
public class EngineWireRendering : ModuleRules
{
    public EngineWireRendering(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "..", "EngineWire", "Private"));
        PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "Private"));
        PrivateDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "Json", "Projects", "UnrealEd", "EditorSubsystem", "AssetRegistry", "AssetTools", "EditorScriptingUtilities", "EngineWire", "RenderCore", "RHI", "MeshDescription", "StaticMeshDescription", "MaterialEditor", "AnimationBlueprintLibrary", "Niagara", "NiagaraEditor", "AudioMixer", "AudioMixerCore", "NonRealtimeAudioRenderer", "SignalProcessing" });

        string EngineDir = Path.GetFullPath(Target.RelativeEnginePath);
        bool bHasVolume = Detect(EngineDir, "SPARSE_VOLUME_DENSE_BUILD") && Detect(EngineDir, "SPARSE_VOLUME_TOPOLOGY");
        PrivateDefinitions.Add(bHasVolume ? "MCP_HAS_SPARSE_VOLUME=1" : "MCP_HAS_SPARSE_VOLUME=0");
        PrivateDefinitions.Add(Detect(EngineDir, "ANIM_POSE_ON_MESH") ? "MCP_HAS_ANIM_POSE_MESH=1" : "MCP_HAS_ANIM_POSE_MESH=0");
        PrivateDefinitions.Add(Detect(EngineDir, "SUBSTRATE_SLAB_HAZE") ? "MCP_HAS_SUBSTRATE_SLAB_HAZE=1" : "MCP_HAS_SUBSTRATE_SLAB_HAZE=0");
        PrivateDefinitions.Add(Detect(EngineDir, "SUBSTRATE_BLENDABLE_GBUFFER") ? "MCP_HAS_SUBSTRATE_BLENDABLE_GBUFFER=1" : "MCP_HAS_SUBSTRATE_BLENDABLE_GBUFFER=0");
        PrivateDefinitions.Add(Detect(EngineDir, "SUBSTRATE_COLORED_TRANSMITTANCE") ? "MCP_HAS_SUBSTRATE_COLORED_TRANSMITTANCE=1" : "MCP_HAS_SUBSTRATE_COLORED_TRANSMITTANCE=0");
        PrivateDefinitions.Add(Detect(EngineDir, "THIN_TRANSLUCENT_SURFACE_COVERAGE") ? "MCP_HAS_THIN_TRANSLUCENT_SURFACE_COVERAGE=1" : "MCP_HAS_THIN_TRANSLUCENT_SURFACE_COVERAGE=0");
        Console.WriteLine("EngineWireRendering: sparse volumes " + (bHasVolume ? "built" : "absent (sparse volume actions refused)"));
    }

    // A FeatureDetection.json row, as EngineWire.Build.cs's shared EngineWireFeatures reads it.
    private bool Detect(string EngineDir, string Name)
    {
        return EngineWireFeatureTable.Detect(this, EngineDir, Name);
    }
}
