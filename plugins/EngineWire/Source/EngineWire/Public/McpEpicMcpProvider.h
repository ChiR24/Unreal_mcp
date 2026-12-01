// Copyright (c) 2025 EngineWire Contributors

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Features/IModularFeature.h"

/**
 * The seam to Epic's own MCP server (the "Unreal MCP" plugin, ModelContextProtocol, Experimental from UE 5.8) and its
 * Toolset Registry, which both run beside EngineWire's /mcp rather than replace it.
 *
 * EngineWire's EngineWireEpicMcp bridge plugin links ModelContextProtocol and ToolsetRegistry where the engine has them
 * (enable_plugin ModelContextProtocol turns it on), so EngineWire itself names neither and loads unchanged on 5.0-5.7. It registers this feature; core reads it for
 * control_editor epic_mcp_status and answers from the plugin manager alone when nobody registered it.
 */
struct FMcpEpicMcpServerState
{
	/** The ModelContextProtocol module is loaded (the plugin is enabled in this project). */
	bool bModuleLoaded = false;
	/** Its HTTP server is listening. */
	bool bRunning = false;
	/** The port it listens on; 0 when it is not running. */
	int32 LivePort = 0;
	/** The port it starts on: -ModelContextProtocolPort= when given, else its Editor Preferences setting. */
	int32 ConfiguredPort = 0;
	FString UrlPath;
	/** It starts with the editor (-ModelContextProtocolStartServer, or its Auto Start Server preference). */
	bool bAutoStart = false;
	/** Its tools/list shows only list_toolsets, describe_toolset and call_tool (its Enable Tool Search preference). */
	bool bToolSearch = false;
};

/** Where EngineWire's own toolset stands in Epic's Toolset Registry. */
struct FMcpEpicToolsetState
{
	/** The registry is loaded (the Toolset Registry plugin is enabled). */
	bool bRegistryLoaded = false;
	/** The EngineWire toolset is registered, so Epic's server (and any other registry client) lists and calls it. */
	bool bRegistered = false;
	/** The scoped token profile its calls run under (UEngineWireSettings::EpicMcpToolsetProfile). */
	FString Profile;
	/** Why it is not registered, empty when it is. */
	FString Reason;
};

class IMcpEpicMcpProvider : public IModularFeature
{
public:
	static FName FeatureName() { return FName(TEXT("McpEpicMcpProvider")); }

	/** The name EngineWire's toolset registers under. EngineWire's own list_editor_toolsets shows it as blocked, and
	 *  call_editor_tool never calls it: a call through it would come back into EngineWire under the profile's scopes. */
	static const TCHAR* ToolsetName() { return TEXT("EngineWire"); }

	virtual ~IMcpEpicMcpProvider() = default;

	/** Game thread only. */
	virtual FMcpEpicMcpServerState GetServerState() const = 0;
	virtual FMcpEpicToolsetState GetToolsetState() const = 0;
};

namespace McpEpicMcp
{
/** The environment variable of the editor process that overrides the Use Epic's Unreal MCP setting: 1, true, on or yes
 *  turns the integration on, 0, false, off or no turns it off; unset (or any other value, logged once) leaves the
 *  setting in charge. */
ENGINEWIRE_API const TCHAR* IntegrationEnvVar();

/**
 * Whether EngineWire works with Epic's Unreal MCP in this editor: lists and calls Epic's editor toolsets
 * (control_editor list_editor_toolsets, call_editor_tool, call_editor_tool_destructive) and registers its own toolset
 * in Epic's Toolset Registry. Off by default, so the two servers stay apart unless a person turns it on: the
 * environment variable above when set, else UEngineWireSettings::bEnableEpicMcp. OutSource is "environment" or
 * "setting". Any thread.
 */
ENGINEWIRE_API bool IntegrationOn(FString* OutSource = nullptr);

/** The 'unreal' gateway tool exactly as EngineWire's tools/list returns it: name, description, inputSchema. */
ENGINEWIRE_API TSharedPtr<FJsonObject> GatewayToolDefinition();

/** The port EngineWire's own /mcp listens on, 0 when it is not listening. Game thread only. */
ENGINEWIRE_API int32 NativeListenPort();
}
