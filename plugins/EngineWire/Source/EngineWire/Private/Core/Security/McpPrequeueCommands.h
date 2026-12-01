#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Foundation/McpCapabilityAuthorization.h"

// The pre-queue gate's console-command check (McpPrequeueGate.cpp runs it in its refusal order).
namespace McpPrequeueGate
{
// Console-command policy, applied BEFORE the queue: every command a payload carries, at any depth, against the same
// ConsoleCommandSecurity::IsBlockedCommand predicate the in-handler check uses, so they cannot drift.
FMcpAuthorizationDecision CheckConsoleCommands(const TSharedPtr<FJsonObject>& Payload);
} // namespace McpPrequeueGate
