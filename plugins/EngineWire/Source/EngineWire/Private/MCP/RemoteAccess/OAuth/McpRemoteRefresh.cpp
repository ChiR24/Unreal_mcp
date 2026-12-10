// New tokens for a grant, and refresh token rotation (RFC 6749 6, RFC 9700 4.14.2): a rotated-out refresh token that
// comes back ends its grant.
#include "MCP/RemoteAccess/OAuth/McpRemoteStorePrivate.h"

#include "HAL/PlatformTime.h"
#include "MCP/RemoteAccess/McpRemoteConfig.h"
#include "MCP/RemoteAccess/Net/McpRemoteCrypto.h"

namespace McpRemoteStoreDetail
{
namespace
{
constexpr int32 MaxAccessTokens = 4096;
}

bool MintLocked(FState& S, FMcpRemoteGrant& Grant, const TArray<FString>& Scopes, FMcpRemoteTokens& Out)
{
	const FMcpRemoteConfig Config = McpRemoteConfig::Get();
	FString AccessHash;
	FString RefreshHash;
	Out.AccessToken = McpRemoteCrypto::NewSecret(TEXT("ewa_"));
	Out.RefreshToken = McpRemoteCrypto::NewSecret(TEXT("ewr_"));
	if (Out.AccessToken.IsEmpty() || Out.RefreshToken.IsEmpty() || !McpRemoteCrypto::TryHashOf(Out.AccessToken, AccessHash)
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
	S.Access.Add(AccessHash, FAccess{ Grant.Id, Scopes, FPlatformTime::Seconds() + Config.AccessTokenSeconds });
	if (!Grant.RefreshHash.IsEmpty())
	{
		Grant.SpentRefreshHashes.Add(Grant.RefreshHash);
		while (Grant.SpentRefreshHashes.Num() > 16)
		{
			Grant.SpentRefreshHashes.RemoveAt(0);
		}
	}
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

bool Refresh(const FString& RefreshToken, const FString& ClientId, const FString& Resource,
	const TArray<FString>& Scopes, FMcpRemoteTokens& Out, FMcpRemoteTokenError& OutError)
{
	FState& S = State();
	FScopeLock Lock(&S.Mutex);
	EnsureLoadedLocked(S);
	FString Hash;
	if (!McpRemoteCrypto::TryHashOf(RefreshToken, Hash))
	{
		return Refuse(OutError, EKind::Unavailable, TEXT("the editor could not compute a digest; try again"));
	}
	FMcpRemoteGrant* Grant = nullptr;
	for (TPair<FString, FMcpRemoteGrant>& Pair : S.Grants)
	{
		if (Pair.Value.SpentRefreshHashes.ContainsByPredicate(
			[&Hash](const FString& Spent) { return Spent.Equals(Hash, ESearchCase::CaseSensitive); }))
		{
			// A rotated-out token came back: one of the two holders is not the app. End the sign-in for both.
			RevokeGrantLocked(S, Pair.Key);
			return Refuse(OutError, EKind::InvalidGrant, TEXT("this refresh token was already used; the sign-in is revoked"));
		}
		Grant = Pair.Value.RefreshHash.Equals(Hash, ESearchCase::CaseSensitive) ? &Pair.Value : Grant;
	}
	const FMcpRemoteConfig Config = McpRemoteConfig::Get();
	if (!Grant || !Grant->ClientId.Equals(ClientId, ESearchCase::CaseSensitive))
	{
		return Refuse(OutError, EKind::InvalidGrant, TEXT("the refresh token is unknown or belongs to another client"));
	}
	const bool bSameAddress = Grant->Resource.StartsWith(Config.Origin + TEXT("/"))
		&& McpRemoteConfig::IsMcpPath(Grant->Resource.Mid(Config.Origin.Len()));
	if (!bSameAddress || (!Resource.IsEmpty() && !Resource.Equals(Grant->Resource, ESearchCase::CaseSensitive))
		|| Grant->LastUsedAt + Config.SignInSeconds < UnixNow())
	{
		RevokeGrantLocked(S, Grant->Id);
		return Refuse(OutError, EKind::InvalidGrant, TEXT("the sign-in expired or the editor's address changed: sign in again"));
	}
	for (const FString& Scope : Scopes)
	{
		if (!Grant->Choice.Scopes.Contains(Scope))
		{
			return Refuse(OutError, EKind::InvalidScope,
				FString::Printf(TEXT("scope '%s' was not granted; a refresh may only narrow"), *Scope.Left(32)));
		}
	}
	if (!MintLocked(S, *Grant, Scopes.Num() > 0 ? Scopes : Grant->Choice.Scopes, Out))
	{
		return Refuse(OutError, EKind::Unavailable, TEXT("the editor could not draw random bytes for the tokens; try again"));
	}
	SaveLocked(S);
	return true;
}
}
