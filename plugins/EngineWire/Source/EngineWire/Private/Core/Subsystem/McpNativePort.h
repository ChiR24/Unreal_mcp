#pragma once

#include "CoreMinimal.h"

class UEngineWireSettings;

// The port native MCP serves /mcp on. Startup (EngineWireSubsystemLifecycle.cpp) binds what Requested names, and the
// remote door's configuration (MCP/RemoteAccess/McpRemoteConfig.cpp) keeps the Remote Access Port off it and off the
// one native MCP listens on now.
namespace McpNativePort
{
/** MCP_NATIVE_PORT read as a port: true with OutPort when it holds a whole number from 1 to 65535. */
bool ParseOverride(const FString& Value, int32& OutPort);

/** The port native MCP starts on for a Native MCP Port setting and an MCP_NATIVE_PORT value: the value when it is a
 *  port, else the setting. 0 asks for this project's own port (McpEndpointFile::ProjectPort), moved up while taken. */
int32 Resolve(int32 SettingPort, const FString& EnvValue);

/** Resolve with these settings and this editor's MCP_NATIVE_PORT. */
int32 Requested(const UEngineWireSettings& Settings);

/** The port native MCP listens on now; 0 while it does not. */
int32 Listening();
void SetListening(int32 Port);
}
