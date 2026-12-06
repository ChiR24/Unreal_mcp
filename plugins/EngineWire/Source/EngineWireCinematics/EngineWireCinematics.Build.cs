// Copyright (c) 2025 EngineWire Contributors

using System.IO;
using UnrealBuildTool;

/**
 * The Cinematics domain pack (v2 L3): gameplay camera feel and combat framing, measured in Play and tuned
 * (manage_character verify_gameplay_camera, tune_gameplay_camera), replays, killcams and photo mode, and the virtual
 * production actions of manage_sequence. Those link their plugins, so each runs in a bridge plugin beside EngineWire
 * that lists its plugin: DMX libraries in EngineWireDMX (verify_dmx_library, patch_dmx_fixtures), nDisplay cluster
 * configurations in EngineWireNDisplay (verify_ndisplay_config, make_ndisplay_config) and Live Link bindings in
 * EngineWireLiveLink (verify_live_link, bind_live_link_subject). This pack refuses them while their bridge is off
 * (DMX_NOT_BUILT, NDISPLAY_NOT_BUILT, LIVELINK_NOT_BUILT; Public/McpActionPack.h) and links none of those plugins.
 *
 * The handlers share EngineWire's private helpers (Foundation/, Core/): the inline ones by header, the rest through
 * ENGINEWIRE_API.
 */
public class EngineWireCinematics : ModuleRules
{
    public EngineWireCinematics(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "..", "EngineWire", "Private"));
        PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "Private"));
        PrivateDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "Json", "Projects", "UnrealEd", "AssetRegistry", "EditorScriptingUtilities", "NetworkReplayStreaming", "UMG", "EngineWire", "RenderCore" });
    }
}
