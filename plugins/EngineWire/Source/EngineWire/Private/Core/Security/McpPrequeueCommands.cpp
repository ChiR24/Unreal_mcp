#include "Core/Security/McpPrequeueCommands.h"

#include "Domains/ConsoleCommand/McpConsolePrivate.h"

namespace McpPrequeueGate
{
namespace
{
// Bounds mirror the payload path scan (McpCapabilityAuthorization.h).
constexpr int32 MaxScanDepth = McpMaxPayloadScanDepth;
constexpr int32 MaxScanNodes = McpMaxPayloadScanNodes;

// Mirrors FMcpPayloadPathScan: the budget is a bound, and hitting it is an
// answer the scan must report rather than silently treat as "nothing found".
struct FCommandScanState
{
	int32 NodeBudget = MaxScanNodes;
	bool bTruncated = false;
};

bool ScanForBlockedCommand(
	const TSharedPtr<FJsonValue>& Value, const FString& Key, int32 Depth, FCommandScanState& State);

bool ObjectHasBlockedCommand(
	const TSharedPtr<FJsonObject>& Object, int32 Depth, FCommandScanState& State)
{
	if (!Object.IsValid())
	{
		return false;
	}
	if (Depth > MaxScanDepth)
	{
		State.bTruncated = true;
		return false;
	}
	for (const auto& Pair : Object->Values)
	{
		if (State.NodeBudget <= 0)
		{
			State.bTruncated = true;
			return false;
		}
		if (ScanForBlockedCommand(Pair.Value, FString(*Pair.Key), Depth + 1, State))
		{
			return true;
		}
	}
	return false;
}

// Recursive, not top-level-only: a nested `command` reaches the same console
// executor as a top-level one, so the pre-queue check has to follow it there.
bool ScanForBlockedCommand(
	const TSharedPtr<FJsonValue>& Value, const FString& Key, int32 Depth, FCommandScanState& State)
{
	if (!Value.IsValid())
	{
		return false;
	}
	if (Depth > MaxScanDepth || State.NodeBudget <= 0)
	{
		State.bTruncated = true;
		return false;
	}
	--State.NodeBudget;

	// Every key the executors actually read. `cmd` is the per-entry key a console
	// batch accepts, so omitting it here let a blocked command
	// wrapped as {"commands":[{"cmd":"..."}]} pass the PRE-queue gate and consume
	// editor-thread work. The post-queue check still refused execution, so this
	// closes a defence-in-depth gap rather than an execution hole -- but the gate
	// exists precisely so such a request never reaches the queue. (Compared in place:
	// a lowered copy per value was an allocation for every node of a large batch.)
	const bool bCommandKey = Key.Equals(TEXT("command"), ESearchCase::IgnoreCase)
		|| Key.Equals(TEXT("commands"), ESearchCase::IgnoreCase) || Key.Equals(TEXT("cmd"), ESearchCase::IgnoreCase);

	if (Value->Type == EJson::String)
	{
		return bCommandKey && ConsoleCommandSecurity::IsBlockedCommand(Value->AsString());
	}
	if (Value->Type == EJson::Object)
	{
		return ObjectHasBlockedCommand(Value->AsObject(), Depth, State);
	}
	if (Value->Type == EJson::Array)
	{
		for (const TSharedPtr<FJsonValue>& Element : Value->AsArray())
		{
			if (ScanForBlockedCommand(Element, Key, Depth + 1, State))
			{
				return true;
			}
		}
	}
	return false;
}

} // namespace

// The in-handler check in Domains/ConsoleCommand stays as post-queue defence in depth.
FMcpAuthorizationDecision CheckConsoleCommands(const TSharedPtr<FJsonObject>& Payload)
{
	FCommandScanState State;
	if (ObjectHasBlockedCommand(Payload, 0, State))
	{
		// The rejected command is deliberately NOT echoed: it is attacker-controlled
		// text and the refusal reason is the same for every blocked command.
		return FMcpAuthorizationDecision::Deny(McpAuthorizationCodes::CommandBlocked,
			TEXT("Console command is blocked by policy and was refused before dispatch."));
	}
	// "I ran out of budget" is not "I found nothing". Padding a payload past the
	// bound would otherwise hide a blocked command from this check entirely.
	if (State.bTruncated)
	{
		return FMcpAuthorizationDecision::Deny(McpAuthorizationCodes::CommandBlocked,
			TEXT("This payload is too large or too deeply nested to check against the "
				 "console-command policy, so it was refused. Send fewer values or flatten it."));
	}
	return FMcpAuthorizationDecision::Allow();
}
} // namespace McpPrequeueGate
