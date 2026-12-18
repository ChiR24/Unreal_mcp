// Room for sign-ins in progress. Anyone who can reach the address can start one for any app (an app's client_id is
// public), so only a sign-in nobody acted on yet ever makes room: one the owner was asked about in the editor, one
// approved and one through a connect link (the owner's approval) stay until they end. One app's sign-ins only ever take
// the place of its own, apps not signed in now share a room that apps signed in and connect links do not use, and an
// app's only sign-in nobody acted on yet never goes to make room for another's.
#include "MCP/RemoteAccess/OAuth/McpRemoteStorePrivate.h"

#include "HAL/PlatformTime.h"
#include "MCP/RemoteAccess/McpRemoteConfig.h"

namespace McpRemoteStoreDetail
{
namespace
{
constexpr int32 MaxSignInsPerApp = 4;
constexpr int32 MaxUnknownSignIns = 32;   // of apps not signed in now, in all

struct FHeld
{
	int32 Count = 0;    // its sign-ins holding room: not through a link, and not yet approved or denied
	int32 Open = 0;     // of those, the ones nobody acted on yet, the only kind that makes room
	FString Oldest;     // the id of its oldest Open one
	double OldestAt = TNumericLimits<double>::Max();
};

bool HoldsRoom(const FMcpRemotePending& Pending)
{
	return !Pending.bThroughLink
		&& (Pending.Status == FMcpRemotePending::EState::Open || Pending.Status == FMcpRemotePending::EState::Waiting);
}

// Apps holding a grant used within the sign-in days: the apps signed in now.
TExactMap<bool> SignedInLocked(const FState& S)
{
	const int64 Oldest = UnixNow() - McpRemoteConfig::Get().SignInSeconds;
	TExactMap<bool> Out;
	for (const TPair<FString, FMcpRemoteGrant>& Pair : S.Grants)
	{
		if (Pair.Value.LastUsedAt >= Oldest)
		{
			Out.Add(Pair.Value.ClientId, true);
		}
	}
	return Out;
}
}

bool MakeSignInRoomLocked(FState& S, const FMcpRemotePending& New)
{
	if (New.bThroughLink)
	{
		return true;   // the owner's approval, made in the editor: never refused, and never takes another's place
	}
	const FString& ClientId = New.ClientId;
	const TExactMap<bool> SignedIn = SignedInLocked(S);
	const bool bOwnRoom = SignedIn.Contains(ClientId);   // not held to the unknown apps' room
	TExactMap<FHeld> ByApp;
	int32 Unknown = 0;
	for (const TPair<FString, FMcpRemotePending>& Pair : S.Pending)
	{
		if (!HoldsRoom(Pair.Value))
		{
			continue;
		}
		FHeld& Held = ByApp.FindOrAdd(Pair.Value.ClientId);
		++Held.Count;
		const bool bOpen = Pair.Value.Status == FMcpRemotePending::EState::Open;
		Held.Open += bOpen ? 1 : 0;
		if (bOpen && Pair.Value.CreatedAt < Held.OldestAt)
		{
			Held.Oldest = Pair.Key;
			Held.OldestAt = Pair.Value.CreatedAt;
		}
		Unknown += SignedIn.Contains(Pair.Value.ClientId) ? 0 : 1;
	}
	const FHeld* Own = ByApp.Find(ClientId);
	const bool bOwnFull = Own && Own->Count >= MaxSignInsPerApp;
	if (bOwnFull || (Own && Unknown >= MaxUnknownSignIns && !bOwnRoom))
	{
		if (!Own->Oldest.IsEmpty())
		{
			S.Pending.Remove(Own->Oldest);
			return true;
		}
		if (bOwnFull)
		{
			return false;   // the owner was asked about each of them: none goes for a newer one
		}
	}
	if (bOwnRoom || Unknown < MaxUnknownSignIns)
	{
		return true;
	}
	// The unknown app holding the most nobody acted on yet, while it keeps one of those (an owner on the approval page
	// keeps the sign-in there, whatever else the app holds); among equals, the one whose oldest is oldest.
	const FHeld* Most = nullptr;
	for (const TPair<FString, FHeld>& Pair : ByApp)
	{
		const bool bMore = !Most || Pair.Value.Open > Most->Open
			|| (Pair.Value.Open == Most->Open && Pair.Value.OldestAt < Most->OldestAt);
		if (!SignedIn.Contains(Pair.Key) && Pair.Value.Open > 1 && bMore)
		{
			Most = &Pair.Value;
		}
	}
	if (!Most)
	{
		return false;
	}
	S.Pending.Remove(Most->Oldest);
	return true;
}
}


namespace McpRemoteStore
{
using namespace McpRemoteStoreDetail;

TArray<FString> SigningInClients()
{
	FState& S = State();
	FScopeLock Lock(&S.Mutex);
	const double Now = FPlatformTime::Seconds();
	TArray<FString> Out;
	for (const TPair<FString, FMcpRemotePending>& Pair : S.Pending)
	{
		if (Pair.Value.CreatedAt + PendingLifeSeconds >= Now)
		{
			Out.Add(Pair.Value.ClientId);
		}
	}
	return Out;
}
}
