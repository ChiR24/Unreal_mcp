#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "EngineWireSubsystem.h"

DECLARE_LOG_CATEGORY_EXTERN(LogMcpConsoleHandlers, Log, All);

namespace ConsoleCommandSecurity
{
// Whether Command is refused for everyone, the command it hands on included (McpConsoleForwarders.cpp).
bool IsBlockedCommand(const FString& Command);

// Whether Command itself is refused for everyone, without what it hands on.
bool IsBlockedAlone(const FString& Command);

// McpConsoleForwarders.cpp: the command Command hands on, when it is one that runs text of its own as another console
// command (ServerExec, SendToConsole, SetBind); false otherwise.
bool ForwardedCommand(const FString& Command, FString& OutForwarded);
}

// McpConsoleVariables.cpp: inspect get_console_variables, each named variable's value, type, last setter and help.
namespace McpConsoleVariables
{
bool HandleGet(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
               TSharedPtr<FMcpBridgeWebSocket> Socket);
// True when a whole word of the name is key, token, secret, password, auth or credential (or their plurals).
bool NamesACredential(const FString& Name);
}
