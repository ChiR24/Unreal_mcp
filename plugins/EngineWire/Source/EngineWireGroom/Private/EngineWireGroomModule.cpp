// Copyright (c) 2025 EngineWire Contributors
//
// The core loads this module only where Unreal has started HairStrandsCore. Otherwise Character answers the actions.

#include "Groom/McpGroom.h"
#include "McpActionPack.h"
#include "Modules/ModuleManager.h"

class FEngineWireGroomModule final : public IModuleInterface
{
public:
#if MCP_HAS_GROOM
	virtual void StartupModule() override { Pack.Register(); }
	virtual void ShutdownModule() override { Pack.Unregister(); }

private:
	FMcpActionPack Pack{TEXT("animation_physics"), {
		{TEXT("verify_groom"), &McpGroom::HandleVerifyGroom, {TEXT("HairStrands")}},
		{TEXT("make_groom"), &McpGroom::HandleMakeGroom, {TEXT("HairStrands")}},
		{TEXT("bind_groom"), &McpGroom::HandleBindGroom, {TEXT("HairStrands")}},
	}};
#endif
};

IMPLEMENT_MODULE(FEngineWireGroomModule, EngineWireGroom)
