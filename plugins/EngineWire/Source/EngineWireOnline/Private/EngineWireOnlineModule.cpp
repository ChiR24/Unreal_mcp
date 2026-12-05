// Copyright (c) 2025 EngineWire Contributors
//
// The Online domain pack (v2 L3 OnlineLiveOps): the Iris replication, lag compensation, online services and LiveOps
// hotfix actions (verify_/configure_iris, verify_/configure_lag_compensation, test_rollback, verify_/configure_online_services, test_matchmaking,
// verify_hotfix, make_hotfix) it adds to manage_networking, and the UGC pack actions (verify_ugc_pack, make_ugc_pack)
// and save system actions (compile_/audit_save_system) it adds to system_control beside the plugin actions. EngineWire's StartupModule loads this module.

#include "Core/Routing/McpConsolidatedActionRouting.h"
#include "Domains/SystemControl/SaveSystem/McpSaveSystem.h"
#include "Iris/McpIris.h"
#include "LagComp/McpLagComp.h"
#include "LiveOps/McpHotfix.h"
#include "Matchmaking/McpMatchmaking.h"
#include "McpActionPack.h"
#include "Modules/ModuleManager.h"
#include "Services/McpOnlineServices.h"
#include "Ugc/McpUgc.h"

namespace
{
// compile_save_system and audit_save_system: one handler reads which from the sub-action.
bool SaveSystem(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	return McpSaveSystem::Handle(Bridge, RequestId, McpConsolidatedActions::GetPayloadSubAction(Payload), Payload, Socket);
}
} // namespace

class FEngineWireOnlineModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		Networking.Register();
		System.Register();
	}
	virtual void ShutdownModule() override
	{
		System.Unregister();
		Networking.Unregister();
	}

private:
	FMcpActionPack Networking{TEXT("manage_networking"), {
		{TEXT("verify_iris"), &McpIris::HandleVerifyIris, {}},
		{TEXT("configure_iris"), &McpIris::HandleConfigureIris, {}},
		{TEXT("verify_lag_compensation"), &McpLagComp::HandleVerifyLagCompensation, {}},
		{TEXT("configure_lag_compensation"), &McpLagComp::HandleConfigureLagCompensation, {}},
		{TEXT("test_rollback"), &McpLagComp::HandleTestRollback, {}},
		{TEXT("test_corrections"), &McpLagComp::HandleTestCorrections, {}},
		{TEXT("verify_online_services"), &McpOnlineServices::HandleVerifyOnlineServices, {}},
		{TEXT("configure_online_services"), &McpOnlineServices::HandleConfigureOnlineServices, {}},
		{TEXT("test_matchmaking"), &McpMatchmaking::HandleTestMatchmaking, {}},
		{TEXT("verify_hotfix"), &McpHotfix::HandleVerifyHotfix, {}},
		{TEXT("make_hotfix"), &McpHotfix::HandleMakeHotfix, {}},
	}};
	FMcpActionPack System{TEXT("system_control"), {
		{TEXT("verify_ugc_pack"), &McpUgc::HandleVerifyUgcPack, {}},
		{TEXT("make_ugc_pack"), &McpUgc::HandleMakeUgcPack, {}},
		{TEXT("compile_save_system"), &SaveSystem, {}},
		{TEXT("audit_save_system"), &SaveSystem, {}},
	}};
};

IMPLEMENT_MODULE(FEngineWireOnlineModule, EngineWireOnline)
