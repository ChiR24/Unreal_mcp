// Copyright (c) 2025 EngineWire Contributors
//
// The Infra domain pack (v2 L3 InfraCI): the platform, XR and build distribution actions (verify_platform, verify_xr,
// configure_xr, verify_build_distribution) it adds to system_control beside the budget actions, and the asset lock
// actions and the submit preflight it adds to manage_asset. EngineWire's StartupModule loads this module.

#include "Build/McpBuild.h"
#include "Locks/McpLocks.h"
#include "McpActionPack.h"
#include "Modules/ModuleManager.h"
#include "Platform/McpPlatform.h"
#include "Preflight/McpPreflight.h"
#include "Xr/McpXr.h"

class FEngineWireInfraModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		System.Register();
		Assets.Register();
	}
	virtual void ShutdownModule() override
	{
		Assets.Unregister();
		System.Unregister();
	}

private:
	FMcpActionPack System{TEXT("system_control"), {
		{TEXT("verify_platform"), &McpPlatform::HandleVerifyPlatform, {}},
		{TEXT("verify_xr"), &McpXr::HandleVerifyXr, {}},
		{TEXT("configure_xr"), &McpXr::HandleConfigureXr, {}},
		{TEXT("verify_build_distribution"), &McpBuild::HandleVerifyBuildDistribution, {}},
	}};
	FMcpActionPack Assets{TEXT("manage_asset"), {
		{TEXT("verify_asset_locks"), &McpLocks::HandleVerifyAssetLocks, {}},
		{TEXT("acquire_asset_locks"), &McpLocks::HandleAcquireAssetLocks, {}},
		{TEXT("release_asset_locks"), &McpLocks::HandleReleaseAssetLocks, {}},
		{TEXT("preflight_submit"), &McpPreflight::HandlePreflightSubmit, {}},
	}};
};

IMPLEMENT_MODULE(FEngineWireInfraModule, EngineWireInfra)
