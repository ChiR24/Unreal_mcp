// Sign-ins between the authorization request and its approval, connect links, and the limiter on owner-token
// attempts: the store's short-lived state, never written to disk.
#include "MCP/RemoteAccess/OAuth/McpRemoteStorePrivate.h"

#include "HAL/PlatformTime.h"
#include "MCP/RemoteAccess/Net/McpRemoteCrypto.h"

namespace McpRemoteStoreDetail
{
namespace
{
constexpr int32 MaxPendingSignIns = 32;
constexpr double PendingLifeSeconds = 600.0;
constexpr double CodeLifeSeconds = 60.0;
constexpr int32 MaxLiveLinks = 4;
constexpr int32 MaxOwnerFailures = 5;
constexpr double OwnerWindowSeconds = 600.0;

void SweepSignInsLocked(FState& S)
{
	const double Now = FPlatformTime::Seconds();
	for (auto It = S.Pending.CreateIterator(); It; ++It)
	{
		if (It.Value().CreatedAt + PendingLifeSeconds < Now)
		{
			It.RemoveCurrent();
		}
	}
	for (auto It = S.Links.CreateIterator(); It; ++It)
	{
		if (It.Value().ExpiresAt < Now)
		{
			It.RemoveCurrent();
		}
	}
	S.OwnerFailures.RemoveAll([Now](double At) { return At + OwnerWindowSeconds < Now; });
}

// Six characters from an alphabet without look-alikes (no 0/O, 1/I/L), shown as ABC-DEF.
FString NewPairCode()
{
	static const TCHAR PairCodeAlphabet[] = TEXT("ABCDEFGHJKMNPQRSTUVWXYZ23456789");
	constexpr int32 AlphabetSize = UE_ARRAY_COUNT(PairCodeAlphabet) - 1;
	TArray<uint8> Bytes;
	if (!McpRemoteCrypto::RandomBytes(Bytes, 6))
	{
		return FString();
	}
	FString Out;
	for (int32 Index = 0; Index < Bytes.Num(); ++Index)
	{
		Out.AppendChar(PairCodeAlphabet[Bytes[Index] % AlphabetSize]);
		if (Index == 2)
		{
			Out.AppendChar(TEXT('-'));
		}
	}
	return Out;
}

// The live sign-in Id names while it is undecided (Open or Waiting): a status, once Approved or Denied, never changes.
FMcpRemotePending* FindUndecidedLocked(FState& S, const FString& Id)
{
	SweepSignInsLocked(S);
	FMcpRemotePending* Found = Id.IsEmpty() ? nullptr : S.Pending.Find(Id);
	return Found && Found->Status != FMcpRemotePending::EState::Approved && Found->Status != FMcpRemotePending::EState::Denied
		? Found : nullptr;
}
}
}

namespace McpRemoteStore
{
using namespace McpRemoteStoreDetail;

FString AddPending(FMcpRemotePending Pending)
{
	FState& S = State();
	FScopeLock Lock(&S.Mutex);
	SweepSignInsLocked(S);
	Pending.Id = McpRemoteCrypto::NewSecret(TEXT(""), 24);
	Pending.PairCode = NewPairCode();
	if (Pending.Id.IsEmpty() || Pending.PairCode.IsEmpty())
	{
		return FString();
	}
	Pending.CreatedAt = FPlatformTime::Seconds();
	while (S.Pending.Num() >= MaxPendingSignIns)
	{
		FString Oldest;
		double OldestAt = TNumericLimits<double>::Max();
		for (const TPair<FString, FMcpRemotePending>& Pair : S.Pending)
		{
			Oldest = Pair.Value.CreatedAt < OldestAt ? Pair.Key : Oldest;
			OldestAt = FMath::Min(OldestAt, Pair.Value.CreatedAt);
		}
		S.Pending.Remove(Oldest);
	}
	const FString Id = Pending.Id;
	S.Pending.Add(Id, MoveTemp(Pending));
	return Id;
}

bool GetPending(const FString& Id, FMcpRemotePending& Out)
{
	FState& S = State();
	FScopeLock Lock(&S.Mutex);
	SweepSignInsLocked(S);
	const FMcpRemotePending* Found = Id.IsEmpty() ? nullptr : S.Pending.Find(Id);
	if (Found)
	{
		Out = *Found;
	}
	return Found != nullptr;
}

bool TakeCode(const FString& Id, FMcpRemotePending& Out)
{
	FState& S = State();
	FScopeLock Lock(&S.Mutex);
	SweepSignInsLocked(S);
	FMcpRemotePending* Found = Id.IsEmpty() ? nullptr : S.Pending.Find(Id);
	if (Found)
	{
		Out = *Found;
		Found->Code.Reset();
	}
	return Found != nullptr;
}

TArray<FMcpRemotePending> ListWaiting()
{
	FState& S = State();
	FScopeLock Lock(&S.Mutex);
	SweepSignInsLocked(S);
	TArray<FMcpRemotePending> Out;
	for (const TPair<FString, FMcpRemotePending>& Pair : S.Pending)
	{
		if (Pair.Value.Status == FMcpRemotePending::EState::Waiting)
		{
			Out.Add(Pair.Value);
		}
	}
	return Out;
}

bool Approve(const FString& Id, const FString& ApprovedBy, const FMcpRemoteChoice& Choice)
{
	FState& S = State();
	FScopeLock Lock(&S.Mutex);
	EnsureLoadedLocked(S);
	FMcpRemotePending* Found = FindUndecidedLocked(S, Id);
	const FString Code = Found && IsApprovable(Choice) ? McpRemoteCrypto::NewSecret(TEXT("ewc_")) : FString();
	FString CodeHash;
	if (Code.IsEmpty() || !McpRemoteCrypto::TryHashOf(Code, CodeHash))
	{
		return false;
	}
	FCode Issued;
	Issued.ClientId = Found->ClientId;
	Issued.ClientName = Found->ClientName;
	Issued.RedirectUri = Found->RedirectUri;
	Issued.bRedirectUriGiven = Found->bRedirectUriGiven;
	Issued.Challenge = Found->CodeChallenge;
	Issued.Resource = Found->Resource;
	Issued.ApprovedBy = ApprovedBy;
	Issued.Choice = Choice;
	Issued.ExpiresAt = FPlatformTime::Seconds() + CodeLifeSeconds;
	S.Codes.Add(CodeHash, MoveTemp(Issued));
	Found->Choice = Choice;
	Found->Code = Code;
	Found->Status = FMcpRemotePending::EState::Approved;
	return true;
}

bool Deny(const FString& Id)
{
	FState& S = State();
	FScopeLock Lock(&S.Mutex);
	FMcpRemotePending* Found = FindUndecidedLocked(S, Id);
	if (Found)
	{
		Found->Status = FMcpRemotePending::EState::Denied;
	}
	return Found != nullptr;
}

bool AskOwner(const FString& Id, const FMcpRemoteChoice& Choice)
{
	FState& S = State();
	FScopeLock Lock(&S.Mutex);
	FMcpRemotePending* Found = FindUndecidedLocked(S, Id);
	if (Found)
	{
		Found->Choice = Choice;
		Found->Status = FMcpRemotePending::EState::Waiting;
	}
	return Found != nullptr;
}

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
	while (S.Links.Num() >= MaxLiveLinks)
	{
		FString Soonest;
		double SoonestAt = TNumericLimits<double>::Max();
		for (const TPair<FString, FLink>& Pair : S.Links)
		{
			Soonest = Pair.Value.ExpiresAt < SoonestAt ? Pair.Key : Soonest;
			SoonestAt = FMath::Min(SoonestAt, Pair.Value.ExpiresAt);
		}
		S.Links.Remove(Soonest);
	}
	S.Links.Add(CodeHash, FLink{ Choice, FPlatformTime::Seconds() + FMath::Clamp(Seconds, 60, 3600) });
	return Code;
}

bool TakeLink(const FString& Code, FMcpRemoteChoice& OutChoice)
{
	FState& S = State();
	FScopeLock Lock(&S.Mutex);
	SweepSignInsLocked(S);
	FLink Link;
	FString CodeHash;
	if (Code.IsEmpty() || !McpRemoteCrypto::TryHashOf(Code, CodeHash) || !S.Links.RemoveAndCopyValue(CodeHash, Link))
	{
		return false;
	}
	OutChoice = Link.Choice;
	return true;
}

bool PeekLink(const FString& Code)
{
	FState& S = State();
	FScopeLock Lock(&S.Mutex);
	SweepSignInsLocked(S);
	FString CodeHash;
	return !Code.IsEmpty() && McpRemoteCrypto::TryHashOf(Code, CodeHash) && S.Links.Contains(CodeHash);
}

void ClearLinks()
{
	FState& S = State();
	FScopeLock Lock(&S.Mutex);
	S.Links.Empty();
}

bool OwnerAttemptAllowed()
{
	FState& S = State();
	FScopeLock Lock(&S.Mutex);
	SweepSignInsLocked(S);
	return S.OwnerFailures.Num() < MaxOwnerFailures;
}

void NoteOwnerAttemptFailed()
{
	FState& S = State();
	FScopeLock Lock(&S.Mutex);
	S.OwnerFailures.Add(FPlatformTime::Seconds());
}
}
