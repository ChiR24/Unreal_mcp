// McpNativeGatewayDefinition.h — static 'unreal' gateway tool definition

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

/**
 * Builds the static, non-canonical 'unreal' gateway tool definition returned by
 * tools/list, always: the only tool a local client is listed. The gateway is NOT registered
 * in FMcpToolRegistry, so it never enters the canonical 23-tool parity set.
 */
TSharedPtr<FJsonObject> BuildUnrealGatewayToolDefinition();

/** The read-only tool's name: search, describe and execute of capabilities whose effect is read. */
inline const TCHAR* const UnrealLookToolName = TEXT("unreal_look");

/**
 * The tools an app signed in from outside this machine is listed: 'unreal' marked as a tool that changes the editor,
 * and 'unreal_look' marked read-only, so a chat app that confirms every call of a tool without readOnlyHint (ChatGPT)
 * runs searches and reads without asking. Local clients keep the one 'unreal' tool.
 */
TArray<TSharedPtr<FJsonObject>> BuildRemoteGatewayToolDefinitions();
