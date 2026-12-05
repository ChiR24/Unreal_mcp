// Copyright (c) 2025 EngineWire Contributors
//
// The Cinematics domain pack (v2 L3): the gameplay camera actions (verify_gameplay_camera, tune_gameplay_camera) it
// adds to manage_character, and the virtual production actions it adds to manage_sequence: DMX libraries
// (verify_dmx_library, patch_dmx_fixtures), nDisplay cluster configurations (verify_ndisplay_config,
// make_ndisplay_config), Live Link bindings (verify_live_link, bind_live_link_subject), and replays, killcams and photo
// mode (verify_replay, fix_replay_coverage, verify_photo_mode). EngineWire's StartupModule loads this module.
// The DMX, nDisplay and Live Link actions link their plugins, so each runs in a bridge plugin of its own
// (EngineWireDMX, EngineWireNDisplay, EngineWireLiveLink): this pack refuses them while that bridge is off.

#include "Camera/McpGameCamera.h"
#include "McpActionPack.h"
#include "Modules/ModuleManager.h"
#include "PhotoMode/McpPhotoMode.h"
#include "Replay/McpReplay.h"

class FEngineWireCinematicsModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		Character.Register();
		Sequence.Register();
	}
	virtual void ShutdownModule() override
	{
		Character.Unregister();
		Sequence.Unregister();
	}

private:
	FMcpActionPack Character{TEXT("manage_character"), {
		{TEXT("verify_gameplay_camera"), &McpGameCamera::HandleVerifyGameplayCamera, {}},
		{TEXT("tune_gameplay_camera"), &McpGameCamera::HandleTuneGameplayCamera, {}},
	}};
	FMcpActionPack Sequence{TEXT("manage_sequence"), {
		{TEXT("verify_dmx_library"), nullptr, {TEXT("DMXEngine")}, TEXT("EngineWireDMX")},
		{TEXT("patch_dmx_fixtures"), nullptr, {TEXT("DMXEngine")}, TEXT("EngineWireDMX")},
		{TEXT("verify_ndisplay_config"), nullptr, {TEXT("nDisplay")}, TEXT("EngineWireNDisplay")},
		{TEXT("make_ndisplay_config"), nullptr, {TEXT("nDisplay")}, TEXT("EngineWireNDisplay")},
		{TEXT("verify_live_link"), nullptr, {TEXT("LiveLink")}, TEXT("EngineWireLiveLink")},
		{TEXT("bind_live_link_subject"), nullptr, {TEXT("LiveLink")}, TEXT("EngineWireLiveLink")},
		{TEXT("verify_replay"), &McpReplay::HandleVerifyReplay, {}},
		{TEXT("fix_replay_coverage"), &McpReplay::HandleFixReplayCoverage, {}},
		{TEXT("verify_photo_mode"), &McpPhotoMode::HandleVerifyPhotoMode, {}},
	}};
};

IMPLEMENT_MODULE(FEngineWireCinematicsModule, EngineWireCinematics)
