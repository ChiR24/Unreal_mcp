// Copyright (c) 2025 EngineWire Contributors
//
// EngineWire's bridge to DMXEngine and DMXProtocol (EngineWireDMX.Build.cs says why it is a plugin of its own): DMX libraries (manage_sequence verify_dmx_library, patch_dmx_fixtures).
// EngineWireCinematics keeps these actions' entries and refuses them while this plugin is off; once it is on, they come here.

#include "Dmx/McpDmx.h"
#include "McpActionPack.h"
#include "Modules/ModuleManager.h"

class FEngineWireDMXModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override { Pack.Register(); }
	virtual void ShutdownModule() override { Pack.Unregister(); }

private:
	FMcpActionPack Pack{TEXT("manage_sequence"), {
		{TEXT("verify_dmx_library"), &McpDmx::HandleVerifyDmxLibrary, {TEXT("DMXEngine")}},
		{TEXT("patch_dmx_fixtures"), &McpDmx::HandlePatchDmxFixtures, {TEXT("DMXEngine")}},
	}};
};

IMPLEMENT_MODULE(FEngineWireDMXModule, EngineWireDMX)
