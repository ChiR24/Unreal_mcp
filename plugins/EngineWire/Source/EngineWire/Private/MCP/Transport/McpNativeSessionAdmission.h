// McpNativeSessionAdmission.h — whether a new native MCP session may open, and which open session leaves to make room;
// whether a tool call may join the pending ones.
//
// Pure: the transport reads its session table into slots under SessionMutex and applies the answer in the same lock
// (FMcpNativeTransport::OpenSession), so a session is counted, replaced and opened in one step.

#pragma once

#include "CoreMinimal.h"

/** One open session, as admission weighs it. */
struct FMcpSessionSlot
{
	FString Id;
	double LastActivity = 0.0;
	// When its initialize answer went out (an implicit session: when it opened); 0 before that.
	double InitializedAt = 0.0;
	// The admission number of its latest tools/call (FMcpNativeSessionRateState::LastCallSeq).
	uint64 LastCallSeq = 0;
	// Its principal came through the remote door.
	bool bRemote = false;
	// Whose it is (McpCapabilityPrincipal::CallOwner of its principal): an app's sessions are counted together.
	FString Owner;
	// A request came after its initialize.
	bool bUsed = false;
	// A tools/call of it was open when the transport listed the open calls.
	bool bCallInFlight = false;
	// A tools/call or a notification stream of it was open then.
	bool bLive = false;
};

enum class EMcpSessionAdmission : uint8
{
	Open,
	// The apps signed in from outside hold their share, and none of it may make room for this app: its own sessions
	// each have a call running, no other app holds two more than it does with one free, and every other session of the
	// share was active within IdleReclaimSeconds or has a call or stream open.
	RemoteFull,
	// Every session is in use or streaming.
	Full,
};

struct FMcpSessionAdmissionDecision
{
	EMcpSessionAdmission Result = EMcpSessionAdmission::Open;
	// The session that leaves to make room; empty when none has to.
	FString Replaced;
	// It left to keep the remote apps within their share, not at the cap.
	bool bRemoteShare = false;
};

// Whether a tool call may join the pending ones (McpSessionAdmission::AdmitCall).
enum class EMcpCallAdmission : uint8
{
	Admit,
	Full,
	SessionFull,
	RemoteFull,
};

namespace McpSessionAdmission
{
constexpr int32 MaxSessions = 16;
// Apps signed in from outside this machine hold at most half the sessions, so they never take the slots this machine's
// own clients need.
constexpr int32 MaxRemoteSessions = MaxSessions / 2;
// A session initialized and never used counts as abandoned this long after its initialize answer.
constexpr double AbandonedGraceSeconds = 5.0;
// At the cap, a session idle this long with no call or stream open has no work to lose, so it makes room well before
// the hour of inactivity that ends a session: a client that exits without DELETE (a crash, Ctrl-C, a container stop)
// would otherwise hold its slot for that hour, and once every slot was held that way nobody could initialize.
constexpr double IdleReclaimSeconds = 120.0;

// Pending in all, SessionPending of its session, RemotePending of apps signed in from outside (a call answered as still
// running keeps its place until its work ends): a tool call joins them under MaxPending, under MaxPerSession, and for an
// app signed in from outside under half of MaxPending, so the remote apps never take the places this machine's clients
// need.
EMcpCallAdmission AdmitCall(int32 Pending, int32 SessionPending, int32 RemotePending, bool bRemote, int32 MaxPending,
	int32 MaxPerSession);

// The admission of a new session for Owner (bRemote: an app signed in from outside). A remote app at its share takes
// the least recently active session, with no call running, of the app holding the most sessions when that app holds at
// least two more than it does, else replaces its own least recently active one, else one of the share abandoned or idle
// for IdleReclaimSeconds: the share splits evenly between the apps, none can push another below its own count while that
// one is in use, and idle sessions keep no app out. Any client at the cap replaces an abandoned session, else one idle
// for IdleReclaimSeconds, never one with a call or stream open. SnapshotSeq is the call
// admission number read before the open calls were listed: a session whose LastCallSeq is above it admitted a call that
// list may have missed, so it is never replaced, and with nothing else to replace the new session is refused.
FMcpSessionAdmissionDecision Decide(const TArray<FMcpSessionSlot>& Sessions, bool bRemote, const FString& Owner,
	uint64 SnapshotSeq, double Now);
}
