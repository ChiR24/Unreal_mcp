// Room for sign-ins in progress. Anyone who can reach the address can start one for any app, so the room is shared by
// app: one app's sign-ins only ever take the place of its own, apps not signed in now share a room that apps signed in
// and connect links (the owner's approval) do not use, and an app's only sign-in never goes to make room for another's.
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
	int32 Count = 0;
	FString Oldest;   // the id of its oldest sign-in
	double OldestAt = TNumericLimits<double>::Max();
};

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
	const FString& ClientId = New.ClientId;
	const TExactMap<bool> SignedIn = SignedInLocked(S);
	const bool bOwnRoom = New.bThroughLink || SignedIn.Contains(ClientId);   // not held to the unknown apps' room
	TExactMap<FHeld> ByApp;
	int32 Unknown = 0;
	for (const TPair<FString, FMcpRemotePending>& Pair : S.Pending)
	{
		FHeld& Held = ByApp.FindOrAdd(Pair.Value.ClientId);
		++Held.Count;
		if (Pair.Value.CreatedAt < Held.OldestAt)
		{
			Held.Oldest = Pair.Key;
			Held.OldestAt = Pair.Value.CreatedAt;
		}
		Unknown += SignedIn.Contains(Pair.Value.ClientId) || Pair.Value.bThroughLink ? 0 : 1;
	}
	const FHeld* Own = ByApp.Find(ClientId);
	if (Own && (Own->Count >= MaxSignInsPerApp || (Unknown >= MaxUnknownSignIns && !bOwnRoom)))
	{
		S.Pending.Remove(Own->Oldest);
		return true;
	}
	if (bOwnRoom || Unknown < MaxUnknownSignIns)
	{
		return true;
	}
	// The unknown app holding the most, while it keeps one; among equals, the one whose oldest is oldest.
	const FHeld* Most = nullptr;
	for (const TPair<FString, FHeld>& Pair : ByApp)
	{
		const bool bMore = !Most || Pair.Value.Count > Most->Count
			|| (Pair.Value.Count == Most->Count && Pair.Value.OldestAt < Most->OldestAt);
		if (!SignedIn.Contains(Pair.Key) && Pair.Value.Count > 1 && bMore)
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
