// Copyright (c) 2025 EngineWire Contributors
//
// The Toolset Registry and Unreal MCP side of IMcpEpicMcpProvider: Epic's server state for epic_mcp_status, and the
// EngineWire toolset kept registered while Use Epic's Unreal MCP is on and EngineWire Toolset Profile names a profile
// with a token; turning either off unregisters it at once. The EngineWireEpicMcp bridge plugin's one module, loaded
// with it; on an engine without the Toolset Registry API it registers nothing.

#include "McpEpicMcpProvider.h"
#include "McpEngineWireToolset.h"

#include "Features/IModularFeatures.h"
#include "Modules/ModuleManager.h"

#if MCP_EPIC_HAS_TOOLSET_REGISTRY
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Editor.h"
#include "EngineWireSettings.h"
#include "Misc/CoreDelegates.h"
#include "ToolsetRegistry/ToolsetRegistry.h"
#if MCP_EPIC_HAS_MCP_SERVER
#include "IModelContextProtocolModule.h"
#include "ModelContextProtocolServer.h"
#include "ModelContextProtocolSettings.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogEngineWireEpicMcp, Log, All);

namespace
{
class FMcpEpicMcpProvider final : public IMcpEpicMcpProvider
{
public:
	virtual FMcpEpicMcpServerState GetServerState() const override
	{
		FMcpEpicMcpServerState State;
#if MCP_EPIC_HAS_MCP_SERVER
		// The Toolset Registry can be on without the server's plugin: its modules are touched only once loaded.
		if (!FModuleManager::Get().IsModuleLoaded(TEXT("ModelContextProtocol"))
#if !MCP_EPIC_SETTINGS_IN_SERVER_MODULE
			|| !FModuleManager::Get().IsModuleLoaded(TEXT("ModelContextProtocolEngine"))
#endif
			)
		{
			return State;
		}
		State.bModuleLoaded = true;
		if (IModelContextProtocolModule* Module = IModelContextProtocolModule::Get())
		{
			const FModelContextProtocolServer* Server = Module->GetServer();
#if MCP_EPIC_HAS_SERVER_IS_RUNNING
			State.bRunning = Server && Server->IsRunning();
			State.LivePort = State.bRunning ? static_cast<int32>(Server->GetPort()) : 0;
#else
			State.bRunning = Server && Server->IsServerRunning();
			State.LivePort = State.bRunning ? static_cast<int32>(Server->GetServerPort()) : 0;
#endif
		}
		State.ConfiguredPort = static_cast<int32>(UE::ModelContextProtocol::GetServerPortNumber());
		State.UrlPath = UE::ModelContextProtocol::GetServerUrlPath();
		State.bAutoStart = UE::ModelContextProtocol::ShouldAutoStartServer();
		State.bToolSearch = GetDefault<UModelContextProtocolSettings>()->bEnableToolSearch;
#endif
		return State;
	}

	virtual FMcpEpicToolsetState GetToolsetState() const override
	{
		FMcpEpicToolsetState State;
		State.bRegistryLoaded = FMcpEngineWireToolset::LiveRegistry() != nullptr;
		State.bRegistered = Registered.IsValid();
		State.Profile = GetDefault<UEngineWireSettings>()->EpicMcpToolsetProfile;
		State.Reason = Reason;
		return State;
	}

	// Registers the toolset when the integration is on and there is a registry and a profile token to run under, and
	// takes it out when any of them goes away. Game thread.
	void Refresh()
	{
		UE::ToolsetRegistry::FToolsetRegistry* Registry = FMcpEngineWireToolset::LiveRegistry();
		FString Why;
		const bool bOn = McpEpicMcp::IntegrationOn();
		const bool bWanted = bOn && Registry && !FMcpEngineWireToolset::ResolveProfileToken(Why).IsEmpty();
		if (!bOn)
		{
			Why = FString::Printf(TEXT("EngineWire's Epic MCP integration is off (Use Epic's Unreal MCP, or %s=1 in the "
				"editor's environment)."), McpEpicMcp::IntegrationEnvVar());
		}
		else if (!Registry)
		{
			Why = TEXT("the Toolset Registry is not running.");
		}
		Reason = bWanted ? FString() : Why;
		if (bWanted && !Registered.IsValid())
		{
			TSharedPtr<FMcpEngineWireToolset> Toolset = MakeShared<FMcpEngineWireToolset>();
			if (Registry->RegisterToolset(Toolset))
			{
				Registered = Toolset;
				UE_LOG(LogEngineWireEpicMcp, Log, TEXT("Registered the %s toolset (profile '%s')."), ToolsetName(),
					*GetDefault<UEngineWireSettings>()->EpicMcpToolsetProfile);
			}
			else
			{
				Reason = FString::Printf(TEXT("another toolset is already registered as %s."), ToolsetName());
			}
		}
		else if (!bWanted && Registered.IsValid())
		{
			if (Registry)
			{
				Registry->UnregisterToolset(Registered);
			}
			Registered.Reset();
			UE_LOG(LogEngineWireEpicMcp, Log, TEXT("Unregistered the %s toolset: %s"), ToolsetName(), *Reason);
		}
	}

	void Shutdown()
	{
		if (Registered.IsValid())
		{
			if (UE::ToolsetRegistry::FToolsetRegistry* Registry = FMcpEngineWireToolset::LiveRegistry())
			{
				Registry->UnregisterToolset(Registered);
			}
			Registered.Reset();
		}
	}

private:
	TSharedPtr<FMcpEngineWireToolset> Registered;
	FString Reason = TEXT("the editor has not finished starting.");
};
} // namespace

class FEngineWireEpicMcpModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		IModularFeatures::Get().RegisterModularFeature(IMcpEpicMcpProvider::FeatureName(), &Provider);
		// The registry is there once the editor has started (an editor subsystem holds it where the engine has no
		// process-wide one).
		if (GEditor)
		{
			Provider.Refresh();
		}
		else
		{
			PostEngineInitHandle = MCP_ON_POST_ENGINE_INIT().AddLambda([this]() { Provider.Refresh(); });
		}
		SettingsChangedHandle = GetMutableDefault<UEngineWireSettings>()->OnSettingChanged().AddLambda(
			[this](UObject*, FPropertyChangedEvent&) { Provider.Refresh(); });
	}

	virtual void ShutdownModule() override
	{
		MCP_ON_POST_ENGINE_INIT().Remove(PostEngineInitHandle);
		if (UObjectInitialized())
		{
			GetMutableDefault<UEngineWireSettings>()->OnSettingChanged().Remove(SettingsChangedHandle);
		}
		Provider.Shutdown();
		IModularFeatures::Get().UnregisterModularFeature(IMcpEpicMcpProvider::FeatureName(), &Provider);
	}

private:
	FMcpEpicMcpProvider Provider;
	FDelegateHandle PostEngineInitHandle;
	FDelegateHandle SettingsChangedHandle;
};
#else
class FEngineWireEpicMcpModule final : public IModuleInterface
{
};
#endif

IMPLEMENT_MODULE(FEngineWireEpicMcpModule, EngineWireEpicMcp)
