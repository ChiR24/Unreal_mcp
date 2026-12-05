// Copyright (c) 2025 EngineWire Contributors
//
// EngineWire's bridge to HairStrands (EngineWireGroom.Build.cs says why it is a plugin of its own): grooms (animation_physics
// verify_groom, make_groom, bind_groom). EngineWireCharacter keeps these actions' entries and refuses them while this
// plugin is off; once it is on, they come here.

#include "Groom/McpGroom.h"
#include "McpActionPack.h"
#include "Modules/ModuleManager.h"

class FEngineWireGroomModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override { Pack.Register(); }
	virtual void ShutdownModule() override { Pack.Unregister(); }

private:
	FMcpActionPack Pack{TEXT("animation_physics"), {
		{TEXT("verify_groom"), &McpGroom::HandleVerifyGroom, {TEXT("HairStrands")}},
		{TEXT("make_groom"), &McpGroom::HandleMakeGroom, {TEXT("HairStrands")}},
		{TEXT("bind_groom"), &McpGroom::HandleBindGroom, {TEXT("HairStrands")}},
	}};
};

IMPLEMENT_MODULE(FEngineWireGroomModule, EngineWireGroom)
