#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "MCP/Execute/McpNativeGatewayReceipt.h"

bool McpRejectReservedParams(
	const TSharedPtr<FJsonObject>& Params, const FString& GatewayAction,
	FMcpSemanticError& OutError);

/** Puts what stands beside params where it belongs, before the call is read: an option into options, any other field the
 *  unreal tool does not have into params, where it is judged like every parameter. Passed over without a word, the action
 *  ran on its defaults. A call with params for a named capability and no operation is an execute: nothing else takes them. */
void McpTidyCall(const TSharedPtr<FJsonObject>& Call);
