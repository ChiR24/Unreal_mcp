// One-time connect links: the owner's approval, made in the editor before an app asks. The first sign-in through one is
// approved from its start and spends the link, in one step under the store's lock.
#include "MCP/RemoteAccess/OAuth/McpRemoteStorePrivate.h"

#include "HAL/PlatformTime.h"
#include "MCP/RemoteAccess/Net/McpRemoteCrypto.h"

namespace McpRemoteStore
{
using namespace McpRemoteStoreDetail;

FString CreateLink(const FMcpRemoteChoice& Choice, int32 Seconds)
{
	const FString Code = McpRemoteCrypto::NewSecret(TEXT(""), 24);
	FString CodeHash;
	if (Code.IsEmpty() || !McpRemoteCrypto::TryHashOf(Code, CodeHash) || !IsApprovable(Choice))
	{
		return FString();
	}
	FState& S = State();
	FScopeLock Lock(&S.Mutex);
	SweepSignInsLocked(S);
	constexpr int32 MaxLiveLinks = 4;
	while (S.Links.Num() >= MaxLiveLinks)
	{
		FString Soonest;
		double SoonestAt = TNumericLimits<double>::Max();
		for (const TPair<FString, FLink>& Pair : S.Links)
		{
			Soonest = Pair.Value.Expires.Mono < SoonestAt ? Pair.Key : Soonest;
			SoonestAt = FMath::Min(SoonestAt, Pair.Value.Expires.Mono);
		}
		S.Links.Remove(Soonest);
	}
	S.Links.Add(CodeHash, FLink{ Choice, FDeadline::In(FMath::Clamp(Seconds, 60, 3600)) });
	return Code;
}

FString ApproveThroughLink(FMcpRemotePending Pending, const FString& LinkCode, const FMcpRemoteChoice& Choice,
	bool& bOutLinkGone)
{
	FState& S = State();
	FScopeLock Lock(&S.Mutex);
	SweepSignInsLocked(S);
	FString LinkHash;
	const bool bHashed = McpRemoteCrypto::TryHashOf(LinkCode, LinkHash);
	bOutLinkGone = LinkCode.IsEmpty() || (bHashed && !S.Links.Contains(LinkHash));
	Pending.Id = bHashed && !bOutLinkGone && HasRegistration(Pending) ? McpRemoteCrypto::NewSecret(TEXT(""), 24) : FString();
	if (Pending.Id.IsEmpty() || !ApproveLocked(S, Pending, TEXT("link"), Choice))
	{
		return FString();
	}
	S.Links.Remove(LinkHash);
	Pending.CreatedAt = FPlatformTime::Seconds();
	const FString Id = Pending.Id;
	S.Pending.Add(Id, MoveTemp(Pending));
	return Id;
}

bool PeekLink(const FString& Code, FMcpRemoteChoice* OutChoice)
{
	FState& S = State();
	FScopeLock Lock(&S.Mutex);
	SweepSignInsLocked(S);
	FString CodeHash;
	const FLink* Link = !Code.IsEmpty() && McpRemoteCrypto::TryHashOf(Code, CodeHash) ? S.Links.Find(CodeHash) : nullptr;
	if (Link && OutChoice)
	{
		*OutChoice = Link->Choice;
	}
	return Link != nullptr;
}

void ClearLinks()
{
	FState& S = State();
	FScopeLock Lock(&S.Mutex);
	S.Links.Empty();
}
}
