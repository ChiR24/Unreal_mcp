// New tokens for a grant, and refresh token rotation (RFC 6749 6, RFC 9700 4.14.2). A refresh token names its grant and
// carries an HMAC under the grant's own key, so a token the grant rotated out is known again for the grant's whole life
// with no list of every one. Only the token whose SHA-256 is the grant's RefreshHash is good: the key opens nothing, it
// only tells the grant's own earlier tokens from made-up ones.
#include "MCP/RemoteAccess/OAuth/McpRemoteStorePrivate.h"

#include "Foundation/McpSecureTokenCompare.h"
#include "HAL/PlatformTime.h"
#include "MCP/RemoteAccess/McpRemoteConfig.h"
#include "MCP/RemoteAccess/Net/McpRemoteCrypto.h"

namespace McpRemoteStoreDetail
{
namespace
{
constexpr int32 MaxAccessTokens = 4096;
constexpr int32 MaxUnsignedSpent = 16;

// ewr_<grant id>.<random>.<HMAC of both under the grant's key>; ids and base64url hold no '.'.
FString SignedRefreshToken(const FString& GrantId, const FString& Key)
{
	const FString Random = McpRemoteCrypto::NewSecret(TEXT(""));
	FString Mac;
	return !Random.IsEmpty() && McpRemoteCrypto::TryMacOf(Key, GrantId + TEXT(".") + Random, Mac)
		? FString::Printf(TEXT("ewr_%s.%s.%s"), *GrantId, *Random, *Mac) : FString();
}

enum class ERefreshUse : uint8 { Unknown, Current, RotatedOut, NoDigest };

// Whose refresh token this is (OutGrantId), and whether it is that grant's current one or one it rotated out.
ERefreshUse FindRefreshLocked(const FState& S, const FString& Token, const FString& Hash, FString& OutGrantId)
{
	for (const TPair<FString, FMcpRemoteGrant>& Pair : S.Grants)
	{
		const bool bCurrent = Pair.Value.RefreshHash.Equals(Hash, ESearchCase::CaseSensitive);
		if (bCurrent || Pair.Value.SpentRefreshHashes.ContainsByPredicate(
			[&Hash](const FString& Spent) { return Spent.Equals(Hash, ESearchCase::CaseSensitive); }))
		{
			OutGrantId = Pair.Key;
			return bCurrent ? ERefreshUse::Current : ERefreshUse::RotatedOut;
		}
	}
	TArray<FString> Parts;
	const bool bSigned = Token.StartsWith(TEXT("ewr_"), ESearchCase::CaseSensitive)
		&& Token.Mid(4).ParseIntoArray(Parts, TEXT("."), false) == 3;
	const FMcpRemoteGrant* Grant = bSigned ? S.Grants.Find(Parts[0]) : nullptr;
	FString Mac;
	if (!Grant || Grant->RefreshKey.IsEmpty())
	{
		return ERefreshUse::Unknown;
	}
	if (!McpRemoteCrypto::TryMacOf(Grant->RefreshKey, Parts[0] + TEXT(".") + Parts[1], Mac))
	{
		return ERefreshUse::NoDigest;
	}
	OutGrantId = Grant->Id;
	return McpConstantTimeTokenEquals(Parts[2], Mac) ? ERefreshUse::RotatedOut : ERefreshUse::Unknown;
}
}

bool MintLocked(FState& S, FMcpRemoteGrant& Grant, const TArray<FString>& Scopes, FMcpRemoteTokens& Out,
	FString& OutAccessHash)
{
	const FMcpRemoteConfig Config = McpRemoteConfig::Get();
	const FString Key = Grant.RefreshKey.IsEmpty() ? McpRemoteCrypto::NewSecret(TEXT("")) : Grant.RefreshKey;
	FString RefreshHash;
	Out.AccessToken = McpRemoteCrypto::NewSecret(TEXT("ewa_"));
	Out.RefreshToken = Key.IsEmpty() ? FString() : SignedRefreshToken(Grant.Id, Key);
	if (Out.AccessToken.IsEmpty() || Out.RefreshToken.IsEmpty() || !McpRemoteCrypto::TryHashOf(Out.AccessToken, OutAccessHash)
		|| !McpRemoteCrypto::TryHashOf(Out.RefreshToken, RefreshHash))
	{
		Out = FMcpRemoteTokens();
		return false;
	}
	SweepTokensLocked(S);
	while (S.Access.Num() >= MaxAccessTokens)
	{
		S.Access.Remove(S.Access.CreateConstIterator().Key());
	}
	S.Access.Add(OutAccessHash, FAccess{ Grant.Id, Scopes, FDeadline::In(Config.AccessTokenSeconds) });
	if (Grant.RefreshKey.IsEmpty() && !Grant.RefreshHash.IsEmpty())
	{
		// The token this replaces was made unsigned (a grant saved before refresh tokens were): only its hash knows it.
		Grant.SpentRefreshHashes.Add(Grant.RefreshHash);
		while (Grant.SpentRefreshHashes.Num() > MaxUnsignedSpent)
		{
			Grant.SpentRefreshHashes.RemoveAt(0);
		}
	}
	Grant.RefreshKey = Key;
	Grant.RefreshHash = RefreshHash;
	Grant.LastUsedAt = UnixNow();
	Out.ExpiresIn = Config.AccessTokenSeconds;
	Out.Scope = FString::Join(Scopes, TEXT(" "));
	return true;
}
}

namespace McpRemoteStore
{
using namespace McpRemoteStoreDetail;
using EKind = FMcpRemoteTokenError::EKind;

bool IsIssued(const FString& Kind, const FString& Value)
{
	FState& S = State();
	FScopeLock Lock(&S.Mutex);
	EnsureLoadedLocked(S);
	FString Hash;
	FString GrantId;
	if (Value.IsEmpty() || !McpRemoteCrypto::TryHashOf(Value, Hash))
	{
		return !Value.IsEmpty();
	}
	const bool bCode = S.Codes.Contains(Hash);
	const bool bAccess = S.Access.Contains(Hash);
	const bool bRefresh = FindRefreshLocked(S, Value, Hash, GrantId) != ERefreshUse::Unknown;
	// A sign-out not saved yet can be asked again with the refresh token it ended, which renews nothing any more.
	bool bUnsaved = false;
	for (const TPair<FString, FMcpRemoteGrant>& Pair : S.Revoked)
	{
		bUnsaved |= Pair.Value.RefreshHash.Equals(Hash, ESearchCase::CaseSensitive);
	}
	return Kind == TEXT("authorization_code") ? bCode : Kind == TEXT("refresh_token") ? bRefresh : bAccess || bRefresh || bUnsaved;
}

bool Refresh(const FString& RefreshToken, const FString& ClientId, const FString& Resource,
	const TArray<FString>& Scopes, FMcpRemoteTokens& Out, FMcpRemoteTokenError& OutError)
{
	FState& S = State();
	FScopeLock Lock(&S.Mutex);
	EnsureLoadedLocked(S);
	FString Hash;
	FString GrantId;
	const ERefreshUse Use = McpRemoteCrypto::TryHashOf(RefreshToken, Hash) ? FindRefreshLocked(S, RefreshToken, Hash, GrantId)
		: ERefreshUse::NoDigest;
	if (Use == ERefreshUse::NoDigest)
	{
		return Refuse(OutError, EKind::Unavailable, TEXT("the editor could not compute a digest; try again"));
	}
	if (Use == ERefreshUse::RotatedOut)
	{
		// A rotated-out token came back: one of the two holders is not the app. End the sign-in for both.
		RevokeGrantLocked(S, GrantId);
		return Refuse(OutError, EKind::InvalidGrant, TEXT("this refresh token was already used; the sign-in is revoked"));
	}
	FMcpRemoteGrant* Grant = Use == ERefreshUse::Current ? S.Grants.Find(GrantId) : nullptr;
	const FMcpRemoteConfig Config = McpRemoteConfig::Get();
	if (!Grant || !Grant->ClientId.Equals(ClientId, ESearchCase::CaseSensitive))
	{
		return Refuse(OutError, EKind::InvalidGrant, TEXT("the refresh token is unknown or belongs to another client"));
	}
	const bool bSameAddress = Grant->Resource.StartsWith(Config.Origin + TEXT("/"))
		&& McpRemoteConfig::IsMcpPath(Grant->Resource.Mid(Config.Origin.Len()));
	if (!bSameAddress || Grant->LastUsedAt + Config.SignInSeconds < UnixNow())
	{
		RevokeGrantLocked(S, Grant->Id);
		return Refuse(OutError, EKind::InvalidGrant, TEXT("the sign-in expired or the editor's address changed: sign in again"));
	}
	if (!Resource.IsEmpty() && !Resource.Equals(Grant->Resource, ESearchCase::CaseSensitive))
	{
		// RFC 8707 2.2: the app named its address wrongly (a case, a trailing slash); its sign-in and token stay.
		return Refuse(OutError, EKind::InvalidTarget, TEXT("resource must be the address this sign-in was made for"));
	}
	for (const FString& Scope : Scopes)
	{
		if (!Grant->Choice.Scopes.Contains(Scope))
		{
			return Refuse(OutError, EKind::InvalidScope,
				FString::Printf(TEXT("scope '%s' was not granted; a refresh may only narrow"), *Scope.Left(32)));
		}
	}
	const FMcpRemoteGrant Before = *Grant;
	FString AccessHash;
	if (!MintLocked(S, *Grant, Scopes.Num() > 0 ? Scopes : Grant->Choice.Scopes, Out, AccessHash))
	{
		return Refuse(OutError, EKind::Unavailable, TEXT("the editor could not draw random bytes for the tokens; try again"));
	}
	if (!SaveLocked(S))
	{
		// A refresh token a restart would forget is never handed out: the one presented stays the grant's.
		*Grant = Before;
		S.Access.Remove(AccessHash);
		Out = FMcpRemoteTokens();
		return Refuse(OutError, EKind::Unavailable,
			TEXT("the editor could not save the renewed sign-in; this refresh token still works: try again"));
	}
	return true;
}
}
