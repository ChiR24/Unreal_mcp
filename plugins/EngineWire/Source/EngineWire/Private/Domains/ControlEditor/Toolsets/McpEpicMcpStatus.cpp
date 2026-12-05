// McpEpicMcpStatus.cpp — control_editor epic_mcp_status: where Epic's own MCP server (the Unreal MCP plugin,
// ModelContextProtocol) and its Toolset Registry stand beside EngineWire's /mcp, and the two seam functions the
// adapter module EngineWireEpicMcp reads back from core.
#include "Domains/ControlEditor/Toolsets/McpEditorToolsets.h"

#include "EngineWireLog.h"
#include "EngineWireSettings.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "MCP/Gateway/McpNativeGatewayDefinition.h"
#include "MCP/Transport/McpNativeTransport.h"
#include "McpConnectionManager.h"
#include "McpEpicMcpProvider.h"

#include "Editor.h"
#include "Features/IModularFeatures.h"
#include "Interfaces/IPluginManager.h"

namespace McpEpicMcp
{
const TCHAR* IntegrationEnvVar()
{
	return TEXT("ENGINEWIRE_EPIC_MCP");
}

bool IntegrationOn(FString* OutSource)
{
	// The environment is read once: it cannot change under a running editor.
	enum class EEnv : uint8 { Unset, On, Off };
	static const EEnv Env = []()
	{
		const FString Value = FPlatformMisc::GetEnvironmentVariable(IntegrationEnvVar()).TrimStartAndEnd().ToLower();
		if (Value.IsEmpty()) return EEnv::Unset;
		if (Value == TEXT("1") || Value == TEXT("true") || Value == TEXT("on") || Value == TEXT("yes")) return EEnv::On;
		if (Value == TEXT("0") || Value == TEXT("false") || Value == TEXT("off") || Value == TEXT("no")) return EEnv::Off;
		UE_LOG(LogEngineWireSubsystem, Warning, TEXT("Ignoring %s='%s' (expected 1 or 0); Use Epic's Unreal MCP decides."),
			IntegrationEnvVar(), *Value);
		return EEnv::Unset;
	}();
	if (OutSource)
	{
		*OutSource = Env == EEnv::Unset ? TEXT("setting") : TEXT("environment");
	}
	return Env == EEnv::Unset ? GetDefault<UEngineWireSettings>()->bEnableEpicMcp : Env == EEnv::On;
}

TSharedPtr<FJsonObject> GatewayToolDefinition()
{
	return BuildUnrealGatewayToolDefinition();
}

int32 NativeListenPort()
{
	const UEngineWireSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
	return Subsystem && Subsystem->NativeTransport && Subsystem->NativeTransport->IsRunning()
		? Subsystem->NativeTransport->GetListenPort() : 0;
}
}

namespace McpEditorToolsets
{
namespace
{
// installed (in this engine), enabled (in this project), and the plugin's own name; installed false on an engine
// without it (before 5.8).
TSharedPtr<FJsonObject> PluginRow(const TCHAR* Name)
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(Name);
	TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
	Row->SetStringField(TEXT("plugin"), Name);
	Row->SetBoolField(TEXT("installed"), Plugin.IsValid());
	Row->SetBoolField(TEXT("enabled"), Plugin.IsValid() && Plugin->IsEnabled());
	return Row;
}

TSharedPtr<FJsonObject> EnablePluginCall(const TCHAR* Plugin)
{
	TSharedPtr<FJsonObject> Params = MakeShared<FJsonObject>();
	Params->SetStringField(TEXT("pluginName"), Plugin);
	TSharedPtr<FJsonObject> Next = MakeShared<FJsonObject>();
	Next->SetStringField(TEXT("operation"), TEXT("execute"));
	Next->SetStringField(TEXT("tool"), TEXT("system_control"));
	Next->SetStringField(TEXT("action"), TEXT("enable_plugin"));
	Next->SetObjectField(TEXT("params"), Params);
	return Next;
}

// The ports EngineWire is set to listen on: its native /mcp and the bridge's WebSocket ports.
TArray<int32> EngineWireConfiguredPorts(const UEngineWireSettings& Settings)
{
	TArray<int32> Ports;
	if (Settings.bEnableNativeMCP && Settings.NativeMCPPort > 0)
	{
		Ports.Add(Settings.NativeMCPPort);
	}
	TArray<FString> Listed;
	Settings.ListenPorts.ParseIntoArray(Listed, TEXT(","));
	for (const FString& Port : Listed)
	{
		const int32 Value = FCString::Atoi(*Port.TrimStartAndEnd());
		if (Value > 0)
		{
			Ports.AddUnique(Value);
		}
	}
	return Ports;
}

// The ports EngineWire's own listeners hold now: the native /mcp's live port and the bridge's listening sockets.
TArray<int32> EngineWireHeldPorts(const UEngineWireSubsystem* Self)
{
	TArray<int32> Ports;
	if (const int32 Native = McpEpicMcp::NativeListenPort())
	{
		Ports.Add(Native);
	}
	if (Self && Self->ConnectionManager.IsValid())
	{
		for (const int32 Port : Self->ConnectionManager->GetListeningPorts())
		{
			Ports.AddUnique(Port);
		}
	}
	return Ports;
}
} // namespace

bool HandleEpicMcpStatus(UEngineWireSubsystem* Self, const FString& RequestId,
                         const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	(void)Payload;
	const UEngineWireSettings* Settings = GetDefault<UEngineWireSettings>();
	const TSharedPtr<FJsonObject> McpPlugin = PluginRow(TEXT("ModelContextProtocol"));
	const TSharedPtr<FJsonObject> RegistryPlugin = PluginRow(TEXT("ToolsetRegistry"));

	TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
	Result->SetObjectField(TEXT("epicMcpPlugin"), McpPlugin);
	Result->SetObjectField(TEXT("toolsetRegistryPlugin"), RegistryPlugin);
	const int32 NativePort = McpEpicMcp::NativeListenPort();
	Result->SetNumberField(TEXT("engineWirePort"), NativePort);
	FString Source;
	const bool bIntegrationOn = McpEpicMcp::IntegrationOn(&Source);
	TSharedPtr<FJsonObject> Integration = MakeShared<FJsonObject>();
	Integration->SetBoolField(TEXT("enabled"), bIntegrationOn);
	Integration->SetStringField(TEXT("source"), Source);
	Integration->SetStringField(TEXT("setting"), TEXT("bEnableEpicMcp"));
	Integration->SetStringField(TEXT("environmentVariable"), McpEpicMcp::IntegrationEnvVar());
	Result->SetObjectField(TEXT("integration"), Integration);

	IModularFeatures& Features = IModularFeatures::Get();
	IMcpEpicMcpProvider* Provider = Features.IsModularFeatureAvailable(IMcpEpicMcpProvider::FeatureName())
		? &Features.GetModularFeature<IMcpEpicMcpProvider>(IMcpEpicMcpProvider::FeatureName()) : nullptr;

	FString Message;
	if (!McpPlugin->GetBoolField(TEXT("installed")))
	{
		Message = TEXT("This engine has no Unreal MCP plugin (Epic ships it, Experimental, from Unreal Engine 5.8). "
			"EngineWire's /mcp is the only MCP server here.");
	}
	else if (!McpPlugin->GetBoolField(TEXT("enabled")))
	{
		Message = TEXT("Epic's Unreal MCP plugin is installed but off in this project. Enable it (and restart the editor) "
			"to run it beside EngineWire; EngineWire works the same either way.");
		Result->SetObjectField(TEXT("nextCall"), EnablePluginCall(TEXT("ModelContextProtocol")));
	}
	else if (!Provider)
	{
		// The plugin is on, but EngineWire's bridge to it is off or not installed (or was built without its API).
		Message = IPluginManager::Get().FindPlugin(TEXT("EngineWireEpicMcp")).IsValid()
			? TEXT("Epic's Unreal MCP plugin is on, but EngineWire's EngineWireEpicMcp bridge, which reads the server's state "
				"and registers the EngineWire toolset, is not running: enable_plugin ModelContextProtocol turns it on (the "
				"editor's next start loads it), or rebuild it against this engine if it is on already.")
			: TEXT("Epic's Unreal MCP plugin is on, but EngineWire's EngineWireEpicMcp bridge plugin is not installed beside "
				"EngineWire: install it to read the server's state and register the EngineWire toolset.");
		if (IPluginManager::Get().FindPlugin(TEXT("EngineWireEpicMcp")).IsValid())
		{
			Result->SetObjectField(TEXT("nextCall"), EnablePluginCall(TEXT("ModelContextProtocol")));
		}
	}

	if (Provider)
	{
		const FMcpEpicToolsetState Toolset = Provider->GetToolsetState();
		TSharedPtr<FJsonObject> ToolsetRow = MakeShared<FJsonObject>();
		ToolsetRow->SetStringField(TEXT("name"), IMcpEpicMcpProvider::ToolsetName());
		ToolsetRow->SetBoolField(TEXT("registered"), Toolset.bRegistered);
		ToolsetRow->SetStringField(TEXT("profile"), Toolset.Profile);
		if (!Toolset.Reason.IsEmpty())
		{
			ToolsetRow->SetStringField(TEXT("reason"), Toolset.Reason);
		}
		Result->SetObjectField(TEXT("engineWireToolset"), ToolsetRow);

		// The server's state exists only where its plugin is on; the messages above say why it is not.
		const FMcpEpicMcpServerState Server = Provider->GetServerState();
		if (Server.bModuleLoaded)
		{
			const int32 EpicPort = Server.bRunning ? Server.LivePort : Server.ConfiguredPort;
			// Epic's server counts as running once it made its HTTP router, whether or not the port could be bound. One
			// port has one listener: where EngineWire's own listener holds Epic's port, Epic's could not bind it.
			const bool bHeldByEngineWire = EngineWireHeldPorts(Self).Contains(EpicPort);
			const bool bConflict = bHeldByEngineWire || EngineWireConfiguredPorts(*Settings).Contains(EpicPort);
			const bool bListening = Server.bRunning && !bHeldByEngineWire;
			TSharedPtr<FJsonObject> ServerRow = MakeShared<FJsonObject>();
			ServerRow->SetBoolField(TEXT("started"), Server.bRunning);
			ServerRow->SetBoolField(TEXT("listening"), bListening);
			ServerRow->SetNumberField(TEXT("port"), Server.LivePort);
			ServerRow->SetNumberField(TEXT("configuredPort"), Server.ConfiguredPort);
			ServerRow->SetStringField(TEXT("urlPath"), Server.UrlPath);
			ServerRow->SetBoolField(TEXT("autoStart"), Server.bAutoStart);
			ServerRow->SetBoolField(TEXT("toolSearch"), Server.bToolSearch);
			const FString Url = FString::Printf(TEXT("http://127.0.0.1:%d%s"), EpicPort, *Server.UrlPath);
			ServerRow->SetStringField(TEXT("url"), Url);
			Result->SetObjectField(TEXT("epicMcpServer"), ServerRow);
			Result->SetBoolField(TEXT("portConflict"), bConflict);

			const TCHAR* const PortHelp = TEXT("Give one of them another port (Editor Preferences > Model Context Protocol > "
				"Server Port Number, or EngineWire's Native MCP Port and Listen Ports).");
			if (Server.bRunning && bHeldByEngineWire)
			{
				Message = FString::Printf(TEXT("Epic's Unreal MCP server started on port %d but cannot listen there: EngineWire "
					"holds that port. %s"), EpicPort, PortHelp);
			}
			else if (bConflict)
			{
				Message = FString::Printf(TEXT("Epic's Unreal MCP server %s port %d, which EngineWire is set to use too: only "
					"the one that binds first listens. %s"), Server.bRunning ? TEXT("holds") : TEXT("is set to start on"), EpicPort, PortHelp);
			}
			else if (Server.bRunning)
			{
				Message = FString::Printf(TEXT("Epic's Unreal MCP server is running at %s beside EngineWire's /mcp on port %d."),
					*Url, NativePort);
			}
			else
			{
				Message = FString::Printf(TEXT("Epic's Unreal MCP plugin is on, but its server is not running: start it with the "
					"console command ModelContextProtocol.StartServer, -ModelContextProtocolStartServer, or its Auto Start "
					"Server preference. It would listen at %s."), *Url);
			}
		}
		if (!Toolset.bRegistered && !Toolset.Reason.IsEmpty())
		{
			Message += TEXT(" EngineWire's toolset is not registered: ") + Toolset.Reason;
		}
	}
	if (!bIntegrationOn)
	{
		Message = FString::Printf(TEXT("EngineWire's Epic MCP integration is off (%s): Epic's editor toolsets are not in "
			"EngineWire's catalog and EngineWire registers no toolset for Epic's server. %s"),
			Source == TEXT("environment") ? *FString::Printf(TEXT("%s=0"), McpEpicMcp::IntegrationEnvVar())
				: TEXT("Use Epic's Unreal MCP is off in Project Settings > Plugins > EngineWire"), *Message);
	}
	Self->SendAutomationResponse(Socket, RequestId, true, Message.TrimEnd(), Result);
	return true;
}
} // namespace McpEditorToolsets
