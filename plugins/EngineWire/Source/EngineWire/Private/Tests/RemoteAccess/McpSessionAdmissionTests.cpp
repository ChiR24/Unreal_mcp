// McpSessionAdmissionTests.cpp — who gets a native MCP session, and as whom a request acts on it. Apps signed in from
// outside hold at most half the sessions: at their share, the oldest of theirs without a call running makes room, and a
// session that admitted a call after the open calls were listed is never the one that leaves (the new session is
// refused instead). At the cap an abandoned session goes first, then one idle long enough, never one with a call or a
// stream open. A session is used through one door only; a request acts as the principal it resolved, whatever another
// request on the same session stored; and an app from outside has one rate window, keyed by its principal alone.

#include "MCP/Transport/McpNativeSessionAdmission.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "MCP/Execute/McpNativeGatewayAuthorization.h"
#include "MCP/Transport/McpNativeTransportPrivate.h"
#include "Misc/AutomationTest.h"

namespace McpSessionAdmissionTest
{
constexpr double Now = 10000.0;

FMcpSessionSlot Slot(const FString& Id, bool bRemote, double IdleSeconds, bool bCallInFlight = false)
{
	FMcpSessionSlot Made;
	Made.Id = Id;
	Made.bRemote = bRemote;
	Made.LastActivity = Now - IdleSeconds;
	Made.InitializedAt = Now - IdleSeconds - 1.0;
	Made.bUsed = true;
	Made.bCallInFlight = bCallInFlight;
	Made.bLive = bCallInFlight;
	return Made;
}

// Eight remote sessions: the first seven with a call running, the eighth idle the longest.
TArray<FMcpSessionSlot> RemoteShare()
{
	TArray<FMcpSessionSlot> Sessions;
	for (int32 Index = 0; Index < McpSessionAdmission::MaxRemoteSessions - 1; ++Index)
	{
		Sessions.Add(Slot(FString::Printf(TEXT("remote-busy-%d"), Index), true, 1.0 + Index, true));
	}
	Sessions.Add(Slot(TEXT("remote-idle"), true, 600.0));
	return Sessions;
}

// Sixteen local sessions, each with a stream open, so none may leave at the cap.
TArray<FMcpSessionSlot> FullOfStreams()
{
	TArray<FMcpSessionSlot> Sessions;
	for (int32 Index = 0; Index < McpSessionAdmission::MaxSessions; ++Index)
	{
		FMcpSessionSlot Streaming = Slot(FString::Printf(TEXT("local-%d"), Index), false, 900.0);
		Streaming.bLive = true;
		Sessions.Add(Streaming);
	}
	return Sessions;
}

FMcpCapabilityPrincipal Principal(const TCHAR* Identity, bool bRemote)
{
	FMcpCapabilityPrincipal Made;
	Made.Identity = Identity;
	Made.bAuthenticated = true;
	Made.bRemote = bRemote;
	return Made;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpSessionAdmissionTest,
	"EngineWire.RemoteAccess.SessionAdmission",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpSessionAdmissionTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpSessionAdmissionTest;
	const uint64 Listed = 40;

	TArray<FMcpSessionSlot> Sessions = RemoteShare();
	FMcpSessionAdmissionDecision Decision = McpSessionAdmission::Decide(Sessions, true, Listed, Now);
	TestTrue(TEXT("at their share, a remote app's new session opens"), Decision.Result == EMcpSessionAdmission::Open);
	TestEqual(TEXT("in place of the remote session without a call running"), Decision.Replaced, FString(TEXT("remote-idle")));
	TestTrue(TEXT("to keep the remote apps within their share"), Decision.bRemoteShare);

	Sessions.Last().LastCallSeq = Listed + 1;
	Decision = McpSessionAdmission::Decide(Sessions, true, Listed, Now);
	TestTrue(TEXT("a session that admitted a call after the listing is busy: the new session is refused"),
		Decision.Result == EMcpSessionAdmission::RemoteFull);
	TestTrue(TEXT("and nothing is replaced"), Decision.Replaced.IsEmpty());
	Sessions.Last().LastCallSeq = Listed;
	TestEqual(TEXT("a call admitted before the listing does not hold its session"),
		McpSessionAdmission::Decide(Sessions, true, Listed, Now).Replaced, FString(TEXT("remote-idle")));

	Sessions.Pop();
	Decision = McpSessionAdmission::Decide(Sessions, true, Listed, Now);
	TestTrue(TEXT("under their share, a remote session opens without replacing any"),
		Decision.Result == EMcpSessionAdmission::Open && Decision.Replaced.IsEmpty());

	Sessions = RemoteShare();
	Decision = McpSessionAdmission::Decide(Sessions, false, Listed, Now);
	TestTrue(TEXT("this machine's client is not held to the remote apps' share"),
		Decision.Result == EMcpSessionAdmission::Open && Decision.Replaced.IsEmpty());

	Sessions = FullOfStreams();
	Decision = McpSessionAdmission::Decide(Sessions, false, Listed, Now);
	TestTrue(TEXT("at the cap with every session streaming, a new session is refused"), Decision.Result == EMcpSessionAdmission::Full);
	Sessions[3].bLive = false;
	Sessions[3].LastActivity = Now - 30.0;
	TestTrue(TEXT("a session idle a short while does not make room"),
		McpSessionAdmission::Decide(Sessions, false, Listed, Now).Result == EMcpSessionAdmission::Full);
	Sessions[5].bLive = false;
	TestEqual(TEXT("one idle long enough does"), McpSessionAdmission::Decide(Sessions, false, Listed, Now).Replaced,
		FString(TEXT("local-5")));
	Sessions[3].bUsed = false;
	Sessions[3].InitializedAt = Now - 30.0;
	TestEqual(TEXT("an abandoned session goes first"), McpSessionAdmission::Decide(Sessions, true, Listed, Now).Replaced,
		FString(TEXT("local-3")));
	Sessions[3].InitializedAt = Now - 1.0;
	TestEqual(TEXT("not within its grace after initialize"), McpSessionAdmission::Decide(Sessions, false, Listed, Now).Replaced,
		FString(TEXT("local-5")));
	Sessions[5].LastCallSeq = Listed + 1;
	Decision = McpSessionAdmission::Decide(Sessions, false, Listed, Now);
	TestTrue(TEXT("at the cap too, a session that just admitted a call is never replaced"),
		Decision.Result == EMcpSessionAdmission::Full && Decision.Replaced.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpSessionPrincipalTest,
	"EngineWire.RemoteAccess.SessionPrincipal",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpSessionPrincipalTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpSessionAdmissionTest;
	const FMcpCapabilityPrincipal Local = Principal(TEXT("scoped:shared"), false);
	const FMcpCapabilityPrincipal Remote = Principal(TEXT("scoped:shared"), true);
	TestFalse(TEXT("the same caller through the same door is no swap"), McpIsNativePrincipalSwap(Remote, Remote));
	TestTrue(TEXT("a session opened through the remote door is not used from this machine"), McpIsNativePrincipalSwap(Remote, Local));
	TestTrue(TEXT("nor one opened here through the remote door"), McpIsNativePrincipalSwap(Local, Remote));
	TestTrue(TEXT("another identity is a swap"), McpIsNativePrincipalSwap(Remote, Principal(TEXT("scoped:other"), true)));

	TestNull(TEXT("no request scope, no principal"), FMcpNativeRequestScope::Find(TEXT("session-a")));
	{
		const FMcpNativeRequestScope Outer(Local, FString());
		TestNull(TEXT("a request with no session acts on none"), FMcpNativeRequestScope::Find(FString()));
		const FMcpNativeRequestScope Inner(Remote, TEXT("session-a"));
		const FMcpCapabilityPrincipal* Found = FMcpNativeRequestScope::Find(TEXT("session-a"));
		TestTrue(TEXT("a request acts as the principal it resolved on its session"), Found && Found->bRemote);
		TestNull(TEXT("and on no other session"), FMcpNativeRequestScope::Find(TEXT("session-b")));
	}
	TestNull(TEXT("the scope ends with the request"), FMcpNativeRequestScope::Find(TEXT("session-a")));

	FMcpCapabilityPrincipal Narrowed = Remote;
	Narrowed.Scopes.Add(EMcpCapabilityScope::Read);
	TestEqual(TEXT("an app from outside has one rate window, whatever its sessions or client says"),
		McpRemoteClientRateKey(Narrowed), McpRemoteClientRateKey(Remote));
	TestNotEqual(TEXT("and its own"), McpRemoteClientRateKey(Principal(TEXT("oauth:grant-b"), true)), McpRemoteClientRateKey(Remote));

	TestEqual(TEXT("this machine's calls belong to its identity, as before"), McpNativeCallOwner(Local), Local.Identity);
	TestNotEqual(TEXT("the same token through the remote door owns its calls apart"),
		McpNativeCallOwner(Remote), McpNativeCallOwner(Local));
	return true;
}
#endif
