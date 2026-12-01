// Copyright (c) 2025 EngineWire Contributors
//
// EngineWire's bridge to nDisplay (EngineWireNDisplay.Build.cs says why it is a plugin of its own): nDisplay cluster configurations (manage_sequence verify_ndisplay_config, make_ndisplay_config).
// EngineWireCinematics keeps these actions' entries and refuses them while this plugin is off; once it is on, they come here.

#include "NDisplay/McpNDisplay.h"
#include "McpActionPack.h"
#include "Modules/ModuleManager.h"

class FEngineWireNDisplayModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override { Pack.Register(); }
	virtual void ShutdownModule() override { Pack.Unregister(); }

private:
	FMcpActionPack Pack{TEXT("manage_sequence"), {
		{TEXT("verify_ndisplay_config"), &McpNDisplay::HandleVerifyNDisplayConfig, {TEXT("nDisplay")}},
		{TEXT("make_ndisplay_config"), &McpNDisplay::HandleMakeNDisplayConfig, {TEXT("nDisplay")}},
	}};
};

IMPLEMENT_MODULE(FEngineWireNDisplayModule, EngineWireNDisplay)
