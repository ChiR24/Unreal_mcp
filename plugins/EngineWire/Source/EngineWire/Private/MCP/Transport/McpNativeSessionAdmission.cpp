#include "MCP/Transport/McpNativeSessionAdmission.h"

namespace
{
// A session admitted a call after the open calls were listed, so it may hold one that list missed.
bool IsNewlyBusy(const FMcpSessionSlot& Slot, uint64 SnapshotSeq)
{
	return Slot.LastCallSeq > SnapshotSeq;
}

// The remote sessions Owner holds (owners compared exactly: an id differing only in letter case is another app's).
int32 HeldBy(const TArray<FMcpSessionSlot>& Sessions, const FString& Owner)
{
	int32 Held = 0;
	for (const FMcpSessionSlot& Slot : Sessions)
	{
		Held += Slot.bRemote && Slot.Owner.Equals(Owner, ESearchCase::CaseSensitive) ? 1 : 0;
	}
	return Held;
}

// At the remote share, the session another app gives up for Owner: of the app holding the most, when it holds at least
// two more than Owner does, its least recently active with no call running; empty when no app holds that many.
FString TakenFromLargerApp(const TArray<FMcpSessionSlot>& Sessions, const FString& Owner, uint64 SnapshotSeq)
{
	const int32 Mine = HeldBy(Sessions, Owner);
	FString Taken;
	int32 TakenHeld = 0;
	double TakenActivity = TNumericLimits<double>::Max();
	for (const FMcpSessionSlot& Slot : Sessions)
	{
		if (!Slot.bRemote || Slot.bCallInFlight || IsNewlyBusy(Slot, SnapshotSeq) || Slot.Owner.Equals(Owner, ESearchCase::CaseSensitive))
		{
			continue;
		}
		const int32 Held = HeldBy(Sessions, Slot.Owner);
		if (Held > Mine + 1 && (Held > TakenHeld || (Held == TakenHeld && Slot.LastActivity < TakenActivity)))
		{
			Taken = Slot.Id;
			TakenHeld = Held;
			TakenActivity = Slot.LastActivity;
		}
	}
	return Taken;
}

// The least recently active session Pick takes; empty when it takes none.
template <typename FPick>
FString LeastRecentlyActive(const TArray<FMcpSessionSlot>& Sessions, uint64 SnapshotSeq, FPick&& Pick)
{
	FString Oldest;
	double OldestActivity = TNumericLimits<double>::Max();
	for (const FMcpSessionSlot& Slot : Sessions)
	{
		if (!IsNewlyBusy(Slot, SnapshotSeq) && Pick(Slot) && Slot.LastActivity < OldestActivity)
		{
			Oldest = Slot.Id;
			OldestActivity = Slot.LastActivity;
		}
	}
	return Oldest;
}

// A session with no work to lose: an abandoned one first (initialized, never used), then one idle long enough; never one
// with a call or a notification stream open. bRemoteOnly: of the apps signed in from outside only.
FString Reclaimable(const TArray<FMcpSessionSlot>& Sessions, uint64 SnapshotSeq, double Now, bool bRemoteOnly)
{
	using namespace McpSessionAdmission;
	const FString Abandoned = LeastRecentlyActive(Sessions, SnapshotSeq, [Now, bRemoteOnly](const FMcpSessionSlot& Slot)
	{
		return (Slot.bRemote || !bRemoteOnly) && !Slot.bLive && !Slot.bUsed && Slot.InitializedAt > 0.0
			&& Now - Slot.InitializedAt >= AbandonedGraceSeconds;
	});
	return !Abandoned.IsEmpty() ? Abandoned : LeastRecentlyActive(Sessions, SnapshotSeq, [Now, bRemoteOnly](const FMcpSessionSlot& Slot)
	{
		return (Slot.bRemote || !bRemoteOnly) && !Slot.bLive && Now - Slot.LastActivity >= IdleReclaimSeconds;
	});
}
}

namespace McpSessionAdmission
{
EMcpCallAdmission AdmitCall(int32 Pending, int32 SessionPending, int32 RemotePending, bool bRemote, int32 MaxPending,
	int32 MaxPerSession)
{
	return Pending >= MaxPending ? EMcpCallAdmission::Full
		: SessionPending >= MaxPerSession ? EMcpCallAdmission::SessionFull
		: bRemote && RemotePending >= MaxPending / 2 ? EMcpCallAdmission::RemoteFull
		: EMcpCallAdmission::Admit;
}

FMcpSessionAdmissionDecision Decide(const TArray<FMcpSessionSlot>& Sessions, bool bRemote, const FString& Owner,
	uint64 SnapshotSeq, double Now)
{
	FMcpSessionAdmissionDecision Decision;
	if (bRemote)
	{
		int32 RemoteSessions = 0;
		for (const FMcpSessionSlot& Slot : Sessions)
		{
			RemoteSessions += Slot.bRemote ? 1 : 0;
		}
		if (RemoteSessions >= MaxRemoteSessions)
		{
			// A chat app opens a session per conversation and seldom ends one (and keeps a notification stream open on
			// each): an app holding two more than this one gives up its oldest without a call running, else this app's
			// own oldest makes room for its newest, else, as at the cap, one of another app's with no work to lose. Each
			// leaves the table under the cap.
			Decision.Replaced = TakenFromLargerApp(Sessions, Owner, SnapshotSeq);
			if (Decision.Replaced.IsEmpty())
			{
				Decision.Replaced = LeastRecentlyActive(Sessions, SnapshotSeq, [&Owner](const FMcpSessionSlot& Slot)
				{
					return Slot.bRemote && !Slot.bCallInFlight && Slot.Owner.Equals(Owner, ESearchCase::CaseSensitive);
				});
			}
			if (Decision.Replaced.IsEmpty())
			{
				Decision.Replaced = Reclaimable(Sessions, SnapshotSeq, Now, true);
			}
			Decision.Result = Decision.Replaced.IsEmpty() ? EMcpSessionAdmission::RemoteFull : EMcpSessionAdmission::Open;
			Decision.bRemoteShare = !Decision.Replaced.IsEmpty();
			return Decision;
		}
	}
	if (Sessions.Num() < MaxSessions)
	{
		return Decision;
	}
	Decision.Replaced = Reclaimable(Sessions, SnapshotSeq, Now, false);
	Decision.Result = Decision.Replaced.IsEmpty() ? EMcpSessionAdmission::Full : EMcpSessionAdmission::Open;
	return Decision;
}
}
