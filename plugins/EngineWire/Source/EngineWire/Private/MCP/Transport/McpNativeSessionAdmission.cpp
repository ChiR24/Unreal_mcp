#include "MCP/Transport/McpNativeSessionAdmission.h"

namespace
{
// A session admitted a call after the open calls were listed, so it may hold one that list missed.
bool IsNewlyBusy(const FMcpSessionSlot& Slot, uint64 SnapshotSeq)
{
	return Slot.LastCallSeq > SnapshotSeq;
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
}

namespace McpSessionAdmission
{
FMcpSessionAdmissionDecision Decide(const TArray<FMcpSessionSlot>& Sessions, bool bRemote, uint64 SnapshotSeq, double Now)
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
			// each): its oldest without a call running makes room for its newest, which leaves the table under the cap.
			Decision.Replaced = LeastRecentlyActive(Sessions, SnapshotSeq,
				[](const FMcpSessionSlot& Slot) { return Slot.bRemote && !Slot.bCallInFlight; });
			Decision.Result = Decision.Replaced.IsEmpty() ? EMcpSessionAdmission::RemoteFull : EMcpSessionAdmission::Open;
			Decision.bRemoteShare = !Decision.Replaced.IsEmpty();
			return Decision;
		}
	}
	if (Sessions.Num() < MaxSessions)
	{
		return Decision;
	}
	// An abandoned session first (initialized, never used), then one idle long enough to have no work to lose; never one
	// with a call or a notification stream open.
	Decision.Replaced = LeastRecentlyActive(Sessions, SnapshotSeq, [Now](const FMcpSessionSlot& Slot)
	{
		return !Slot.bLive && !Slot.bUsed && Slot.InitializedAt > 0.0 && Now - Slot.InitializedAt >= AbandonedGraceSeconds;
	});
	if (Decision.Replaced.IsEmpty())
	{
		Decision.Replaced = LeastRecentlyActive(Sessions, SnapshotSeq, [Now](const FMcpSessionSlot& Slot)
		{
			return !Slot.bLive && Now - Slot.LastActivity >= IdleReclaimSeconds;
		});
	}
	Decision.Result = Decision.Replaced.IsEmpty() ? EMcpSessionAdmission::Full : EMcpSessionAdmission::Open;
	return Decision;
}
}
