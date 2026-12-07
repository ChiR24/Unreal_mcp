#include "MCP/RemoteAccess/OAuth/McpRemoteStore.h"

#include "EngineWireSettings.h"
#include "Foundation/McpSecureTokenCompare.h"
#include "HAL/PlatformTime.h"
#include "MCP/RemoteAccess/McpRemoteConfig.h"
#include "MCP/RemoteAccess/Net/McpRemoteCrypto.h"
#include "MCP/RemoteAccess/OAuth/McpRemoteStorePrivate.h"

namespace McpRemoteStoreDetail
{
namespace
{
constexpr int32 MaxAccessTokens = 4096;

void SweepTokensLocked(FState& S)
{
	const double Now = FPlatformTime::Seconds();
	for (auto It = S.Codes.CreateIterator(); It; ++It)
	{
		// A used code is remembered 10 minutes past its life, so a replay can still be caught and answered.
		if (It.Value().ExpiresAt + 600.0 < Now)
		{
			It.RemoveCurrent();
		}
	}
	for (auto It = S.Access.CreateIterator(); It; ++It)
	{
		if (It.Value().ExpiresAt < Now)
		{
			It.RemoveCurrent();
		}
	}
}

// A verifier is 43-128 unreserved characters (RFC 7636 4.1).
bool IsPkceVerifier(const FString& Verifier)
{
	if (Verifier.Len() < 43 || Verifier.Len() > 128)
	{
		return false;
	}
	for (const TCHAR Ch : Verifier)
	{
		if (!(FChar::IsAlnum(Ch) && Ch < 128) && Ch != TEXT('-') && Ch != TEXT('.') && Ch != TEXT('_') && Ch != TEXT('~'))
		{
			return false;
		}
	}
	return true;
}

// New tokens for a grant: the access token in memory, the refresh token rotated (the old one spent).
bool MintLocked(FState& S, FMcpRemoteGrant& Grant, const TArray<FString>& Scopes, FMcpRemoteTokens& Out)
{
	const FMcpRemoteConfig Config = McpRemoteConfig::Get();
	Out.AccessToken = McpRemoteCrypto::NewSecret(TEXT("ewa_"));
	Out.RefreshToken = McpRemoteCrypto::NewSecret(TEXT("ewr_"));
	if (Out.AccessToken.IsEmpty() || Out.RefreshToken.IsEmpty())
	{
		return false;
	}
	SweepTokensLocked(S);
	while (S.Access.Num() >= MaxAccessTokens)
	{
		S.Access.Remove(S.Access.CreateConstIterator().Key());
	}
	S.Access.Add(McpRemoteCrypto::HashOf(Out.AccessToken),
		FAccess{ Grant.Id, Scopes, FPlatformTime::Seconds() + Config.AccessTokenSeconds });
	if (!Grant.RefreshHash.IsEmpty())
	{
		Grant.SpentRefreshHashes.Add(Grant.RefreshHash);
		while (Grant.SpentRefreshHashes.Num() > 16)
		{
			Grant.SpentRefreshHashes.RemoveAt(0);
		}
	}
	Grant.RefreshHash = McpRemoteCrypto::HashOf(Out.RefreshToken);
	Grant.LastUsedAt = UnixNow();
	Out.ExpiresIn = Config.AccessTokenSeconds;
	Out.Scope = FString::Join(Scopes, TEXT(" "));
	return true;
}
}
}

namespace McpRemoteStore
{
using namespace McpRemoteStoreDetail;

bool RedeemCode(const FString& Code, const FString& ClientId, const FString& RedirectUri, const FString& Verifier,
	const FString& Resource, FMcpRemoteTokens& Out, FString& OutError)
{
	FState& S = State();
	FScopeLock Lock(&S.Mutex);
	EnsureLoadedLocked(S);
	SweepTokensLocked(S);
	FCode* Found = S.Codes.Find(McpRemoteCrypto::HashOf(Code));
	if (!Found || (Found->ExpiresAt < FPlatformTime::Seconds() && !Found->bUsed))
	{
		OutError = TEXT("the authorization code is unknown or expired");
		return false;
	}
	if (Found->bUsed)
	{
		RevokeGrantLocked(S, Found->GrantId);
		OutError = TEXT("the authorization code was already used; the sign-in it made is revoked");
		return false;
	}
	Found->bUsed = true;  // one try: a wrong verifier spends the code too
	if (!Found->ClientId.Equals(ClientId, ESearchCase::CaseSensitive)
		|| (!RedirectUri.IsEmpty() && !Found->RedirectUri.Equals(RedirectUri, ESearchCase::CaseSensitive)))
	{
		OutError = TEXT("the code was issued to another client or redirect_uri");
		return false;
	}
	if (!IsPkceVerifier(Verifier) || !McpConstantTimeTokenEquals(McpRemoteCrypto::HashOf(Verifier), Found->Challenge))
	{
		OutError = TEXT("code_verifier does not match the code_challenge (PKCE S256)");
		return false;
	}
	if (!Resource.IsEmpty() && !Resource.Equals(Found->Resource, ESearchCase::CaseSensitive))
	{
		OutError = TEXT("resource differs from the one the code was issued for");
		return false;
	}
	FMcpRemoteGrant Grant;
	Grant.Id = McpRemoteCrypto::NewSecret(TEXT("g_"), 12);
	Grant.ClientId = Found->ClientId;
	Grant.ClientName = Found->ClientName;
	Grant.Resource = Found->Resource;
	Grant.Choice = Found->Choice;
	Grant.ApprovedBy = Found->ApprovedBy;
	Grant.CreatedAt = UnixNow();
	if (Grant.Id.IsEmpty() || !MintLocked(S, Grant, Grant.Choice.Scopes, Out))
	{
		OutError = TEXT("the editor could not draw random bytes for the tokens");
		return false;
	}
	Found->GrantId = Grant.Id;
	S.Grants.Add(Grant.Id, Grant);
	SaveLocked(S);
	TrimGrantsLocked(S);
	return true;
}

bool Refresh(const FString& RefreshToken, const FString& ClientId, const FString& Resource,
	const TArray<FString>& Scopes, FMcpRemoteTokens& Out, FString& OutError)
{
	FState& S = State();
	FScopeLock Lock(&S.Mutex);
	EnsureLoadedLocked(S);
	const FString Hash = McpRemoteCrypto::HashOf(RefreshToken);
	FMcpRemoteGrant* Grant = nullptr;
	for (TPair<FString, FMcpRemoteGrant>& Pair : S.Grants)
	{
		if (Pair.Value.SpentRefreshHashes.ContainsByPredicate(
			[&Hash](const FString& Spent) { return Spent.Equals(Hash, ESearchCase::CaseSensitive); }))
		{
			// A rotated-out token came back: one of the two holders is not the app. End the sign-in for both.
			RevokeGrantLocked(S, Pair.Key);
			OutError = TEXT("this refresh token was already used; the sign-in is revoked");
			return false;
		}
		Grant = Pair.Value.RefreshHash.Equals(Hash, ESearchCase::CaseSensitive) ? &Pair.Value : Grant;
	}
	const FMcpRemoteConfig Config = McpRemoteConfig::Get();
	if (!Grant || !Grant->ClientId.Equals(ClientId, ESearchCase::CaseSensitive))
	{
		OutError = TEXT("the refresh token is unknown or belongs to another client");
		return false;
	}
	const bool bSameAddress = Grant->Resource.StartsWith(Config.Origin + TEXT("/"))
		&& McpRemoteConfig::IsMcpPath(Grant->Resource.Mid(Config.Origin.Len()));
	if (!bSameAddress || (!Resource.IsEmpty() && !Resource.Equals(Grant->Resource, ESearchCase::CaseSensitive))
		|| Grant->LastUsedAt + Config.SignInSeconds < UnixNow())
	{
		RevokeGrantLocked(S, Grant->Id);
		OutError = TEXT("the sign-in expired or the editor's address changed: sign in again");
		return false;
	}
	for (const FString& Scope : Scopes)
	{
		if (!Grant->Choice.Scopes.Contains(Scope))
		{
			OutError = FString::Printf(TEXT("scope '%s' was not granted; a refresh may only narrow"), *Scope.Left(32));
			return false;
		}
	}
	if (!MintLocked(S, *Grant, Scopes.Num() > 0 ? Scopes : Grant->Choice.Scopes, Out))
	{
		OutError = TEXT("the editor could not draw random bytes for the tokens");
		return false;
	}
	SaveLocked(S);
	return true;
}

void RevokeToken(const FString& Token, const FString& ClientId)
{
	FState& S = State();
	FScopeLock Lock(&S.Mutex);
	EnsureLoadedLocked(S);
	const FString Hash = McpRemoteCrypto::HashOf(Token);
	if (const FAccess* Access = S.Access.Find(Hash))
	{
		const FMcpRemoteGrant* Grant = S.Grants.Find(Access->GrantId);
		if (Grant && Grant->ClientId.Equals(ClientId, ESearchCase::CaseSensitive))
		{
			S.Access.Remove(Hash);
		}
		return;
	}
	for (const TPair<FString, FMcpRemoteGrant>& Pair : S.Grants)
	{
		if (Pair.Value.ClientId.Equals(ClientId, ESearchCase::CaseSensitive)
			&& Pair.Value.RefreshHash.Equals(Hash, ESearchCase::CaseSensitive))
		{
			RevokeGrantLocked(S, Pair.Key);
			return;
		}
	}
}

bool RevokeGrant(const FString& GrantId)
{
	FState& S = State();
	FScopeLock Lock(&S.Mutex);
	EnsureLoadedLocked(S);
	const bool bFound = S.Grants.Contains(GrantId);
	RevokeGrantLocked(S, GrantId);
	return bFound;
}

TArray<FMcpRemoteGrant> ListGrants()
{
	FState& S = State();
	FScopeLock Lock(&S.Mutex);
	EnsureLoadedLocked(S);
	TArray<FMcpRemoteGrant> Out;
	S.Grants.GenerateValueArray(Out);
	return Out;
}

FMcpCapabilityPrincipal ResolveAccess(const FString& AccessToken, const FString& Resource)
{
	FMcpCapabilityPrincipal Principal;
	if (!AccessToken.StartsWith(TEXT("ewa_")))
	{
		return Principal;
	}
	FState& S = State();
	FScopeLock Lock(&S.Mutex);
	EnsureLoadedLocked(S);
	const FAccess* Access = S.Access.Find(McpRemoteCrypto::HashOf(AccessToken));
	FMcpRemoteGrant* Grant = Access && Access->ExpiresAt >= FPlatformTime::Seconds() ? S.Grants.Find(Access->GrantId) : nullptr;
	if (!Grant || !Grant->Resource.Equals(Resource, ESearchCase::CaseSensitive))
	{
		return Principal;
	}
	Grant->LastUsedAt = UnixNow();
	Principal.Identity = TEXT("oauth:") + Grant->Id;
	Principal.Scopes = ScopesOf(Access->Scopes);
	Principal.AllowedPathPrefixes = Grant->Choice.Paths;
	Principal.AuthorityRevision = McpCapabilityPrincipal::AuthorityRevision(*GetDefault<UEngineWireSettings>());
	Principal.bAuthenticated = Principal.Scopes.Num() > 0;
	Principal.bRemote = true;
	return Principal;
}
}
