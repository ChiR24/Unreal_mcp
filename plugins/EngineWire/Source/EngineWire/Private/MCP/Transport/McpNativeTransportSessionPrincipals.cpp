// The principal each native session acts as: bound at initialize to the principal that request resolved, checked on
// every later request so a session never changes hands or doors, and refreshed so a narrowed profile takes
// effect at once. A request itself always acts as the principal it resolved (FMcpNativeRequestScope).
#include "MCP/Transport/McpNativeTransportPrivate.h"
#include "MCP/Execute/McpNativeGatewayAuthorization.h"

namespace
{
// The request scope of this thread: a pointer to a stack object, so the thread-local stays trivial.
thread_local FMcpNativeRequestScope* GRequestScope = nullptr;
}

FMcpNativeRequestScope::FMcpNativeRequestScope(const FMcpCapabilityPrincipal& InPrincipal, const FString& InSessionId)
	: Principal(InPrincipal)
	, SessionId(InSessionId)
	, Previous(GRequestScope)
{
	GRequestScope = this;
}

FMcpNativeRequestScope::~FMcpNativeRequestScope()
{
	GRequestScope = Previous;
}

const FMcpCapabilityPrincipal* FMcpNativeRequestScope::Find(const FString& SessionId)
{
	for (const FMcpNativeRequestScope* Scope = GRequestScope; Scope && !SessionId.IsEmpty(); Scope = Scope->Previous)
	{
		if (Scope->SessionId.Equals(SessionId, ESearchCase::CaseSensitive))
		{
			return &Scope->Principal;
		}
	}
	return nullptr;
}

void FMcpNativeTransport::BindSessionPrincipal(const FString& SessionId, const FMcpCapabilityPrincipal& Caller)
{
	if (SessionId.IsEmpty())
	{
		return;
	}
	FScopeLock Lock(&SessionMutex);
	SessionPrincipals.Add(SessionId, Caller);
}

FMcpCapabilityPrincipal FMcpNativeTransport::GetSessionPrincipal(const FString& SessionId)
{
	// The request this thread serves on that session: its own authority, door included. A concurrent request on the
	// same session (a local and a remote client of one scoped token, say) never lends it another.
	if (const FMcpCapabilityPrincipal* Own = FMcpNativeRequestScope::Find(SessionId))
	{
		return *Own;
	}
	FScopeLock Lock(&SessionMutex);
	if (const FMcpCapabilityPrincipal* Found = SessionPrincipals.Find(SessionId))
	{
		return *Found;
	}
	return FMcpCapabilityPrincipal{};
}

bool FMcpNativeTransport::VerifySessionPrincipal(
	const FString& SessionId, const FMcpCapabilityPrincipal& Presented)
{
	FScopeLock Lock(&SessionMutex);
	FMcpCapabilityPrincipal* Bound = SessionPrincipals.Find(SessionId);
	// A session with no bound principal predates binding or was already torn
	// down; session validation owns that case, so this gate stays out of it.
	if (!Bound)
	{
		return true;
	}
	if (McpIsNativePrincipalSwap(*Bound, Presented))
	{
		return false;
	}
	// Same identity through the same door, so the same caller: take its authority as it is NOW. The session kept the
	// scopes, prefixes and quotas of the moment it was created, so a profile narrowed in the settings kept its old reach
	// on every session opened before the edit. Quota state is keyed by identity, so nothing resets.
	*Bound = Presented;
	return true;
}
