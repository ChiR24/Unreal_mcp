#include "Core/Security/McpPrequeueGate.h"

#include "Misc/ScopeLock.h"

// RequestId -> the principal the gate allowed it for, until the request ends: its reply, or a refusal or drop before it
// reached a handler (the doors forget what they never hand over). An entry is never pushed out for a newer one: a call
// still running would then run as nobody, and nobody is held to no path. Full, it takes no more: the gate refuses the
// new call instead.
namespace McpPrequeueGate
{
namespace
{
constexpr int32 MaxRemembered = 512;

FCriticalSection& PrincipalMutex()
{
	static FCriticalSection Mutex;
	return Mutex;
}

TMap<FString, FMcpCapabilityPrincipal>& PrincipalByRequest()
{
	static TMap<FString, FMcpCapabilityPrincipal> Map;
	return Map;
}
} // namespace

bool RememberRequestPrincipal(const FString& RequestId, const FMcpCapabilityPrincipal& Principal)
{
	if (RequestId.IsEmpty())
	{
		return true;
	}
	FScopeLock Lock(&PrincipalMutex());
	// mcp-cap: input (full, the gate refuses the new call with AUTOMATION_QUEUE_FULL in McpPrequeueGate.cpp)
	if (!PrincipalByRequest().Contains(RequestId) && PrincipalByRequest().Num() >= MaxRemembered)
	{
		return false;
	}
	PrincipalByRequest().Add(RequestId, Principal);
	return true;
}

int32 RememberedRequestPrincipals()
{
	FScopeLock Lock(&PrincipalMutex());
	return PrincipalByRequest().Num();
}

bool FindRequestPrincipal(const FString& RequestId, FMcpCapabilityPrincipal& OutPrincipal)
{
	FScopeLock Lock(&PrincipalMutex());
	const FMcpCapabilityPrincipal* Found = PrincipalByRequest().Find(RequestId);
	if (!Found)
	{
		return false;
	}
	OutPrincipal = *Found;
	return true;
}

void ForgetRequestPrincipal(const FString& RequestId)
{
	FScopeLock Lock(&PrincipalMutex());
	PrincipalByRequest().Remove(RequestId);
}
} // namespace McpPrequeueGate
