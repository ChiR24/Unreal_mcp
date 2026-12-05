// Copyright (c) 2025 EngineWire Contributors
//
// EngineWire's bridge to ChaosCaching (EngineWireChaosCache.Build.cs says why it is a plugin of its own): Chaos
// simulation caches (animation_physics verify_sim_cache, record_sim_cache with a baseline compare, compare_sim_cache).
// EngineWirePhysics keeps these actions' entries and refuses them while this plugin is off; once it is on, they come here.

#include "SimCache/McpSimCache.h"
#include "McpActionPack.h"
#include "Modules/ModuleManager.h"

class FEngineWireChaosCacheModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override { Pack.Register(); }
	virtual void ShutdownModule() override { Pack.Unregister(); }

private:
	FMcpActionPack Pack{TEXT("animation_physics"), {
		{TEXT("verify_sim_cache"), &McpSimCache::HandleVerifySimCache, {TEXT("ChaosCaching")}},
		{TEXT("record_sim_cache"), &McpSimCache::HandleRecordSimCache, {TEXT("ChaosCaching")}},
		{TEXT("compare_sim_cache"), &McpSimCache::HandleCompareSimCache, {TEXT("ChaosCaching")}},
	}};
};

IMPLEMENT_MODULE(FEngineWireChaosCacheModule, EngineWireChaosCache)
