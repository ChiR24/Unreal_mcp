// Copyright (c) 2025 EngineWire Contributors
//
// EngineWire's bridge to LiveLink (EngineWireLiveLink.Build.cs says why it is a plugin of its own): Live Link bindings (manage_sequence verify_live_link, bind_live_link_subject).
// EngineWireCinematics keeps these actions' entries and refuses them while this plugin is off; once it is on, they come here.

#include "LiveLink/McpLiveLink.h"
#include "McpActionPack.h"
#include "Modules/ModuleManager.h"

class FEngineWireLiveLinkModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override { Pack.Register(); }
	virtual void ShutdownModule() override { Pack.Unregister(); }

private:
	FMcpActionPack Pack{TEXT("manage_sequence"), {
		{TEXT("verify_live_link"), &McpLiveLink::HandleVerifyLiveLink, {TEXT("LiveLink")}},
		{TEXT("bind_live_link_subject"), &McpLiveLink::HandleBindLiveLinkSubject, {TEXT("LiveLink")}},
	}};
};

IMPLEMENT_MODULE(FEngineWireLiveLinkModule, EngineWireLiveLink)
