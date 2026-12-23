// Sign-ins between the authorization request and its approval, and the limiter on owner-token attempts: with connect
// links (McpRemoteConnectLinks.cpp), the store's short-lived state, never written to disk.
#include "MCP/RemoteAccess/OAuth/McpRemoteStorePrivate.h"

#include "HAL/PlatformTime.h"
#include "MCP/RemoteAccess/Net/McpRemoteCrypto.h"
#include "MCP/RemoteAccess/OAuth/McpRemoteClients.h"

namespace McpRemoteStoreDetail
{
namespace
{
constexpr double CodeLifeSeconds = 60.0;
constexpr int32 MaxOwnerFailures = 5;
constexpr double OwnerWindowSeconds = 600.0;
constexpr int32 MaxFinishedSignIns = 32;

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

// Pending is over: denied, or its code handed over. It stays only so that its page, sent twice, says again how it ended.
// A sign-in that is over holds no room (MakeSignInRoomLocked), and anyone may decline one of their own, so past 32 of
// these the one over longest goes. One approved whose code its page has not taken yet is not over.
void FinishLocked(FState& S, FMcpRemotePending& Pending)
{
	Pending.Code.Reset();
	Pending.FinishedAt = Pending.FinishedAt > 0.0 ? Pending.FinishedAt : FPlatformTime::Seconds();
	int32 Finished = 0;
	FString Longest;
	double LongestAt = TNumericLimits<double>::Max();
	for (const TPair<FString, FMcpRemotePending>& Pair : S.Pending)
	{
		const double At = Pair.Value.FinishedAt;
		Finished += At > 0.0 ? 1 : 0;
		if (At > 0.0 && At < LongestAt)
		{
			Longest = Pair.Key;
			LongestAt = At;
		}
	}
	if (Finished > MaxFinishedSignIns)
	{
		S.Pending.Remove(Longest);
	}
}
}

bool HasRegistration(const FMcpRemotePending& New)
{
	FMcpRemoteClient Registered;
	return !New.bSelfRegistered || McpRemoteClients::FindRegistered(New.ClientId, Registered);
}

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
		if (It.Value().Expires.Passed())
		{
			It.RemoveCurrent();
		}
	}
	S.OwnerFailures.RemoveAll([Now](double At) { return At + OwnerWindowSeconds < Now; });
}

bool ApproveLocked(FState& S, FMcpRemotePending& Pending, const FString& ApprovedBy, const FMcpRemoteChoice& Choice)
{
	const FString Code = IsApprovable(Choice) ? McpRemoteCrypto::NewSecret(TEXT("ewc_")) : FString();
	FString CodeHash;
	if (Code.IsEmpty() || !McpRemoteCrypto::TryHashOf(Code, CodeHash))
	{
		return false;
	}
	FCode Issued;
	Issued.ClientId = Pending.ClientId;
	Issued.ClientName = Pending.ClientName;
	Issued.RedirectUri = Pending.RedirectUri;
	Issued.bRedirectUriGiven = Pending.bRedirectUriGiven;
	Issued.Challenge = Pending.CodeChallenge;
	Issued.Resource = Pending.Resource;
	Issued.ApprovedBy = ApprovedBy;
	Issued.Choice = Choice;
	Issued.Expires = FDeadline::In(CodeLifeSeconds);
	S.Codes.Add(CodeHash, MoveTemp(Issued));
	Pending.Choice = Choice;
	Pending.Code = Code;
	Pending.Status = FMcpRemotePending::EState::Approved;
	return true;
}
}

namespace McpRemoteStore
{
using namespace McpRemoteStoreDetail;

FString AddPending(FMcpRemotePending Pending, bool* bOutBusy)
{
	FState& S = State();
	FScopeLock Lock(&S.Mutex);
	EnsureLoadedLocked(S);
	SweepSignInsLocked(S);
	Pending.Id = McpRemoteCrypto::NewSecret(TEXT(""), 24);
	Pending.PairCode = NewPairCode();
	const bool bCanStart = !Pending.Id.IsEmpty() && !Pending.PairCode.IsEmpty() && HasRegistration(Pending);
	const bool bBusy = bCanStart && !MakeSignInRoomLocked(S, Pending);
	if (bOutBusy)
	{
		*bOutBusy = bBusy;
	}
	if (!bCanStart || bBusy)
	{
		return FString();
	}
	Pending.CreatedAt = FPlatformTime::Seconds();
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
	}
	if (Found && (Out.Status == FMcpRemotePending::EState::Approved || Out.Status == FMcpRemotePending::EState::Denied))
	{
		FinishLocked(S, *Found);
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
	return Found && ApproveLocked(S, *Found, ApprovedBy, Choice);
}

bool Deny(const FString& Id)
{
	FState& S = State();
	FScopeLock Lock(&S.Mutex);
	FMcpRemotePending* Found = FindUndecidedLocked(S, Id);
	if (Found)
	{
		Found->Status = FMcpRemotePending::EState::Denied;
		FinishLocked(S, *Found);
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
