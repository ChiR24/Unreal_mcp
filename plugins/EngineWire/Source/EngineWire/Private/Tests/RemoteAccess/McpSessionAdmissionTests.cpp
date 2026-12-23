// McpSessionAdmissionTests.cpp — who gets a native MCP session, and as whom a request acts on it. Apps signed in from
// outside hold at most half the sessions: at their share, an app holding two more than the new one's gives up its
// oldest without a call running, else the new one's own oldest makes room, so the share splits evenly and no app keeps
// another out; a session that admitted a call after the open calls were listed is never the one that leaves (the new
// session is refused instead), and sessions of the share left idle keep no app out. At the cap an abandoned session
// goes first, then one idle long enough, never one with a call or a stream open. A session is used through one door
// only; a request acts as the principal it resolved, whatever another request on the same session stored; and an app
// from outside has one rate window, keyed by its principal alone.

#include "MCP/Transport/McpNativeSessionAdmission.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "MCP/Execute/McpNativeGatewayAuthorization.h"
#include "MCP/Transport/McpNativeTransportPrivate.h"
#include "Misc/AutomationTest.h"

namespace McpSessionAdmissionTest
{
constexpr double Now = 10000.0;
// The app the single-app cases are about (McpCapabilityPrincipal::CallOwner of its principal).
const TCHAR* const One = TEXT("remote:oauth:g_one");

FMcpSessionSlot Slot(const FString& Id, bool bRemote, double IdleSeconds, bool bCallInFlight = false, const TCHAR* Owner = One)
{
	FMcpSessionSlot Made;
	Made.Id = Id;
	Made.bRemote = bRemote;
	Made.Owner = bRemote ? Owner : TEXT("local");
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

int32 HeldBy(const TArray<FMcpSessionSlot>& Sessions, const TCHAR* Owner)
{
	return Sessions.FilterByPredicate([Owner](const FMcpSessionSlot& Slot)
	{
		return Slot.Owner.Equals(Owner, ESearchCase::CaseSensitive);
	}).Num();
}

// A session opened for Owner as the transport applies the decision: the replaced one leaves, the new one is the most
// recently active. False when it is refused.
bool OpenFor(TArray<FMcpSessionSlot>& Sessions, const TCHAR* Owner)
{
	static int32 Opened = 0;
	const FMcpSessionAdmissionDecision Decision = McpSessionAdmission::Decide(Sessions, true, Owner, 40, Now);
	if (Decision.Result != EMcpSessionAdmission::Open)
	{
		return false;
	}
	Sessions.RemoveAll([&Decision](const FMcpSessionSlot& Slot) { return Slot.Id == Decision.Replaced; });
	++Opened;
	Sessions.Add(Slot(FString::Printf(TEXT("%s-%d"), Owner, Opened), true, -static_cast<double>(Opened), false, Owner));
	return true;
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
	"EngineWire.RemoteAccess.SessionAdmission.Rules",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpSessionAdmissionTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpSessionAdmissionTest;
	const uint64 Listed = 40;

	TArray<FMcpSessionSlot> Sessions = RemoteShare();
	FMcpSessionAdmissionDecision Decision = McpSessionAdmission::Decide(Sessions, true, One, Listed, Now);
	TestTrue(TEXT("at their share, a remote app's new session opens"), Decision.Result == EMcpSessionAdmission::Open);
	TestEqual(TEXT("in place of the remote session without a call running"), Decision.Replaced, FString(TEXT("remote-idle")));
	TestTrue(TEXT("to keep the remote apps within their share"), Decision.bRemoteShare);

	Sessions.Last().LastCallSeq = Listed + 1;
	Decision = McpSessionAdmission::Decide(Sessions, true, One, Listed, Now);
	TestTrue(TEXT("a session that admitted a call after the listing is busy: the new session is refused"),
		Decision.Result == EMcpSessionAdmission::RemoteFull);
	TestTrue(TEXT("and nothing is replaced"), Decision.Replaced.IsEmpty());
	Sessions.Last().LastCallSeq = Listed;
	TestEqual(TEXT("a call admitted before the listing does not hold its session"),
		McpSessionAdmission::Decide(Sessions, true, One, Listed, Now).Replaced, FString(TEXT("remote-idle")));

	Sessions.Pop();
	Decision = McpSessionAdmission::Decide(Sessions, true, One, Listed, Now);
	TestTrue(TEXT("under their share, a remote session opens without replacing any"),
		Decision.Result == EMcpSessionAdmission::Open && Decision.Replaced.IsEmpty());

	Sessions = RemoteShare();
	Decision = McpSessionAdmission::Decide(Sessions, false, TEXT("local"), Listed, Now);
	TestTrue(TEXT("this machine's client is not held to the remote apps' share"),
		Decision.Result == EMcpSessionAdmission::Open && Decision.Replaced.IsEmpty());

	Sessions = FullOfStreams();
	Decision = McpSessionAdmission::Decide(Sessions, false, TEXT("local"), Listed, Now);
	TestTrue(TEXT("at the cap with every session streaming, a new session is refused"), Decision.Result == EMcpSessionAdmission::Full);
	Sessions[3].bLive = false;
	Sessions[3].LastActivity = Now - 30.0;
	TestTrue(TEXT("a session idle a short while does not make room"),
		McpSessionAdmission::Decide(Sessions, false, TEXT("local"), Listed, Now).Result == EMcpSessionAdmission::Full);
	Sessions[5].bLive = false;
	TestEqual(TEXT("one idle long enough does"), McpSessionAdmission::Decide(Sessions, false, TEXT("local"), Listed, Now).Replaced,
		FString(TEXT("local-5")));
	Sessions[3].bUsed = false;
	Sessions[3].InitializedAt = Now - 30.0;
	TestEqual(TEXT("an abandoned session goes first"), McpSessionAdmission::Decide(Sessions, true, One, Listed, Now).Replaced,
		FString(TEXT("local-3")));
	Sessions[3].InitializedAt = Now - 1.0;
	TestEqual(TEXT("not within its grace after initialize"), McpSessionAdmission::Decide(Sessions, false, TEXT("local"), Listed, Now).Replaced,
		FString(TEXT("local-5")));
	Sessions[5].LastCallSeq = Listed + 1;
	Decision = McpSessionAdmission::Decide(Sessions, false, TEXT("local"), Listed, Now);
	TestTrue(TEXT("at the cap too, a session that just admitted a call is never replaced"),
		Decision.Result == EMcpSessionAdmission::Full && Decision.Replaced.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpSessionEvenShareTest,
	"EngineWire.RemoteAccess.SessionAdmission.EvenShare",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The share between apps: one app (any scoped key or sign-in, a read-only one included) that opens session after session
// takes the others' only down to an even split, and never keeps them out.
bool FMcpSessionEvenShareTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpSessionAdmissionTest;
	const TCHAR* const Owners = TEXT("remote:oauth:g_owners");
	const TCHAR* const Other = TEXT("remote:scoped:reader");
	TArray<FMcpSessionSlot> Sessions;
	for (int32 Index = 0; Index < McpSessionAdmission::MaxRemoteSessions; ++Index)
	{
		Sessions.Add(Slot(FString::Printf(TEXT("owners-%d"), Index), true, 100.0 - Index, false, Owners));
	}
	FMcpSessionAdmissionDecision Decision = McpSessionAdmission::Decide(Sessions, true, Other, 40, Now);
	TestEqual(TEXT("an app with none takes the oldest session of the app holding the share"), Decision.Replaced,
		FString(TEXT("owners-0")));
	bool bAllOpened = true;
	for (int32 Attempt = 0; Attempt < 3 * McpSessionAdmission::MaxRemoteSessions; ++Attempt)
	{
		bAllOpened &= OpenFor(Sessions, Other);
	}
	TestTrue(TEXT("it opens every session it asks for"), bAllOpened);
	TestEqual(TEXT("but after 24 the other app still holds half the share"), HeldBy(Sessions, Owners),
		McpSessionAdmission::MaxRemoteSessions / 2);
	TestEqual(TEXT("and the app opening them the other half, its own oldest making room"), HeldBy(Sessions, Other),
		McpSessionAdmission::MaxRemoteSessions / 2);
	TestTrue(TEXT("the other app opens sessions again"), OpenFor(Sessions, Owners) && OpenFor(Sessions, Owners));
	TestEqual(TEXT("in place of its own: the split stays even"), HeldBy(Sessions, Owners), McpSessionAdmission::MaxRemoteSessions / 2);

	Sessions.Reset();
	for (int32 Index = 0; Index < McpSessionAdmission::MaxRemoteSessions; ++Index)
	{
		Sessions.Add(Slot(FString::Printf(TEXT("busy-%d"), Index), true, 10.0, true, Owners));
	}
	TestTrue(TEXT("every session of the share with a call running: a new app is refused"),
		McpSessionAdmission::Decide(Sessions, true, Other, 40, Now).Result == EMcpSessionAdmission::RemoteFull);
	Sessions[4].bCallInFlight = false;
	TestEqual(TEXT("one free: it is taken"), McpSessionAdmission::Decide(Sessions, true, Other, 40, Now).Replaced,
		FString(TEXT("busy-4")));

	// Two apps at four each, the reader's sessions the older: the owner's app replaces its own; an app whose owner differs
	// only in letter case holds none, so it takes the oldest session there is.
	Sessions.Reset();
	for (int32 Index = 0; Index < McpSessionAdmission::MaxRemoteSessions / 2; ++Index)
	{
		Sessions.Add(Slot(FString::Printf(TEXT("owners-%d"), Index), true, 50.0 - Index, false, Owners));
		Sessions.Add(Slot(FString::Printf(TEXT("reader-%d"), Index), true, 100.0 - Index, false, Other));
	}
	TestEqual(TEXT("at an even split an app replaces its own"), McpSessionAdmission::Decide(Sessions, true, Owners, 40, Now).Replaced,
		FString(TEXT("owners-0")));
	TestEqual(TEXT("an owner differing only in letter case is another app"),
		McpSessionAdmission::Decide(Sessions, true, TEXT("remote:oauth:G_OWNERS"), 40, Now).Replaced, FString(TEXT("reader-0")));

	// Eight apps at one session each (an app that signed in again is another grant), all left idle: a ninth is not kept
	// out, while sessions in use keep their places.
	Sessions.Reset();
	for (int32 Index = 0; Index < McpSessionAdmission::MaxRemoteSessions; ++Index)
	{
		Sessions.Add(Slot(FString::Printf(TEXT("single-%d"), Index), true, 300.0 + Index, false,
			*FString::Printf(TEXT("remote:oauth:g_single%d"), Index)));
	}
	TestEqual(TEXT("eight apps holding one idle session each: a new app takes the one idle longest"),
		McpSessionAdmission::Decide(Sessions, true, Other, 40, Now).Replaced, FString(TEXT("single-7")));
	for (FMcpSessionSlot& Single : Sessions)
	{
		Single.LastActivity = Now - 30.0;
	}
	TestTrue(TEXT("each active within two minutes: it is refused"),
		McpSessionAdmission::Decide(Sessions, true, Other, 40, Now).Result == EMcpSessionAdmission::RemoteFull);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpCallAdmissionTest,
	"EngineWire.RemoteAccess.SessionAdmission.PendingCalls",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The pending tool calls (16, 4 a session): apps signed in from outside hold at most half, so a client on this machine
// always finds a place while they fill theirs.
bool FMcpCallAdmissionTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const auto Admit = [](int32 Pending, int32 Session, int32 Remote, bool bRemote)
	{
		return McpSessionAdmission::AdmitCall(Pending, Session, Remote, bRemote, 16, 4);
	};
	TestTrue(TEXT("a remote app's call joins while the remote apps hold 7"), Admit(7, 3, 7, true) == EMcpCallAdmission::Admit);
	TestTrue(TEXT("not once they hold 8, half the places"), Admit(8, 3, 8, true) == EMcpCallAdmission::RemoteFull);
	TestTrue(TEXT("while a local client's call still joins"), Admit(8, 0, 8, false) == EMcpCallAdmission::Admit);
	TestTrue(TEXT("up to the cap"), Admit(15, 0, 8, false) == EMcpCallAdmission::Admit);
	TestTrue(TEXT("and no further, for anyone"), Admit(16, 0, 8, false) == EMcpCallAdmission::Full);
	TestTrue(TEXT("a session holds at most 4"), Admit(5, 4, 0, false) == EMcpCallAdmission::SessionFull);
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
