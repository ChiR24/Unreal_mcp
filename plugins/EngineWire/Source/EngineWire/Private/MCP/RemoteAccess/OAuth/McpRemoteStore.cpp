#include "MCP/RemoteAccess/OAuth/McpRemoteStore.h"

#include "EngineWireSettings.h"
#include "Foundation/McpSecureTokenCompare.h"
#include "HAL/PlatformTime.h"
#include "MCP/RemoteAccess/Net/McpRemoteCrypto.h"
#include "MCP/RemoteAccess/OAuth/McpRemoteStorePrivate.h"

namespace McpRemoteStoreDetail
{
namespace
{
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

// RFC 6749 4.1.3: a redirect_uri the authorization request named must come again, the same; one it left out (the
// client's only registered URI was used) may come or not, and when it comes it must be that URI.
bool RedirectAgrees(const FCode& Issued, const FString& Presented)
{
	return Presented.IsEmpty() ? !Issued.bRedirectUriGiven : Issued.RedirectUri.Equals(Presented, ESearchCase::CaseSensitive);
}
}

void SweepTokensLocked(FState& S)
{
	for (auto It = S.Codes.CreateIterator(); It; ++It)
	{
		// A used code is remembered 10 minutes past its life, so a replay can still be caught and answered.
		if (It.Value().Expires.Passed(600.0))
		{
			It.RemoveCurrent();
		}
	}
	for (auto It = S.Access.CreateIterator(); It; ++It)
	{
		if (It.Value().Expires.Passed())
		{
			It.RemoveCurrent();
		}
	}
}
}

namespace McpRemoteStore
{
using namespace McpRemoteStoreDetail;
using EKind = FMcpRemoteTokenError::EKind;

bool RedeemCode(const FString& Code, const FString& ClientId, const FString& RedirectUri, const FString& Verifier,
	const FString& Resource, FMcpRemoteTokens& Out, FMcpRemoteTokenError& OutError)
{
	FState& S = State();
	FScopeLock Lock(&S.Mutex);
	EnsureLoadedLocked(S);
	SweepTokensLocked(S);
	FString CodeHash;
	FString VerifierHash;
	if (!McpRemoteCrypto::TryHashOf(Code, CodeHash) || !McpRemoteCrypto::TryHashOf(Verifier, VerifierHash))
	{
		return Refuse(OutError, EKind::Unavailable, TEXT("the editor could not compute a digest; try again"));
	}
	FCode* Found = S.Codes.Find(CodeHash);
	if (!Found || (Found->Expires.Passed() && !Found->bUsed))
	{
		return Refuse(OutError, EKind::InvalidGrant, TEXT("the authorization code is unknown or expired"));
	}
	if (Found->bUsed)
	{
		RevokeGrantLocked(S, Found->GrantId);
		return Refuse(OutError, EKind::InvalidGrant, TEXT("the authorization code was already used; the sign-in it made is revoked"));
	}
	Found->bUsed = true;  // one try: a wrong client, redirect_uri or verifier spends the code too
	if (RedirectUri.IsEmpty() && Found->bRedirectUriGiven)
	{
		return Refuse(OutError, EKind::InvalidRequest, TEXT("redirect_uri is required: the authorization request named one"));
	}
	if (!Found->ClientId.Equals(ClientId, ESearchCase::CaseSensitive) || !RedirectAgrees(*Found, RedirectUri))
	{
		return Refuse(OutError, EKind::InvalidGrant, TEXT("the code was issued to another client or redirect_uri"));
	}
	if (!IsPkceVerifier(Verifier) || !McpConstantTimeTokenEquals(VerifierHash, Found->Challenge))
	{
		return Refuse(OutError, EKind::InvalidGrant, TEXT("code_verifier does not match the code_challenge (PKCE S256)"));
	}
	if (!Resource.IsEmpty() && !Resource.Equals(Found->Resource, ESearchCase::CaseSensitive))
	{
		Found->bUsed = false;  // the app proved the code is its own: it may name the address right within its minute
		return Refuse(OutError, EKind::InvalidTarget, TEXT("resource differs from the one the code was issued for"));
	}
	FMcpRemoteGrant Grant;
	Grant.Id = McpRemoteCrypto::NewSecret(TEXT("g_"), 12);
	Grant.ClientId = Found->ClientId;
	Grant.ClientName = Found->ClientName;
	Grant.Resource = Found->Resource;
	Grant.Choice = Found->Choice;
	Grant.ApprovedBy = Found->ApprovedBy;
	Grant.CreatedAt = UnixNow();
	FString AccessHash;
	if (Grant.Id.IsEmpty() || !MintLocked(S, Grant, Grant.Choice.Scopes, Out, AccessHash))
	{
		Found->bUsed = false;  // nothing was issued: the app may exchange the code again within its minute
		return Refuse(OutError, EKind::Unavailable, TEXT("the editor could not draw random bytes for the tokens; try again"));
	}
	S.Grants.Add(Grant.Id, Grant);
	const TArray<FMcpRemoteGrant> Dropped = TrimGrantsLocked(S, Grant.Id);
	if (!SaveLocked(S))
	{
		// Tokens a restart would forget are never handed out: the store is as it was, and the code works once more.
		S.Grants.Remove(Grant.Id);
		S.Access.Remove(AccessHash);
		for (const FMcpRemoteGrant& Kept : Dropped)
		{
			S.Grants.Add(Kept.Id, Kept);
		}
		Found->bUsed = false;
		Out = FMcpRemoteTokens();
		return Refuse(OutError, EKind::Unavailable, TEXT("the editor could not save the sign-in; try again"));
	}
	for (const FMcpRemoteGrant& Gone : Dropped)
	{
		DropAccessLocked(S, Gone.Id);
	}
	Found->GrantId = Grant.Id;
	return true;
}

bool RevokeToken(const FString& Token, const FString& ClientId)
{
	FState& S = State();
	FScopeLock Lock(&S.Mutex);
	EnsureLoadedLocked(S);
	FString Hash;
	if (!McpRemoteCrypto::TryHashOf(Token, Hash))
	{
		return false;
	}
	if (const FAccess* Access = S.Access.Find(Hash))
	{
		const FMcpRemoteGrant* Grant = S.Grants.Find(Access->GrantId);
		if (Grant && Grant->ClientId.Equals(ClientId, ESearchCase::CaseSensitive))
		{
			S.Access.Remove(Hash);
		}
		return true;
	}
	// A grant whose sign-out is not saved yet is still found by its refresh token, so revoking again tries again.
	for (const TExactMap<FMcpRemoteGrant>* Grants : { &S.Grants, &S.Revoked })
	{
		for (const TPair<FString, FMcpRemoteGrant>& Pair : *Grants)
		{
			if (Pair.Value.ClientId.Equals(ClientId, ESearchCase::CaseSensitive)
				&& Pair.Value.RefreshHash.Equals(Hash, ESearchCase::CaseSensitive))
			{
				return RevokeGrantLocked(S, Pair.Key);
			}
		}
	}
	return true;
}

bool RevokeGrant(const FString& GrantId, bool* bOutSaved)
{
	FState& S = State();
	FScopeLock Lock(&S.Mutex);
	EnsureLoadedLocked(S);
	const bool bFound = !GrantId.IsEmpty() && (S.Grants.Contains(GrantId) || S.Revoked.Contains(GrantId));
	const bool bSaved = !bFound || RevokeGrantLocked(S, GrantId);
	if (bOutSaved)
	{
		*bOutSaved = bSaved;
	}
	return bFound;
}

TArray<FMcpRemoteGrant> ListGrants()
{
	FState& S = State();
	FScopeLock Lock(&S.Mutex);
	EnsureLoadedLocked(S);
	TArray<FMcpRemoteGrant> Out;
	S.Grants.GenerateValueArray(Out);
	for (const TPair<FString, FMcpRemoteGrant>& Pair : S.Revoked)
	{
		Out.Add(Pair.Value);
	}
	return Out;
}

bool HasGrant(const FString& GrantId)
{
	FState& S = State();
	FScopeLock Lock(&S.Mutex);
	EnsureLoadedLocked(S);
	return S.Grants.Contains(GrantId);
}

FMcpCapabilityPrincipal ResolveAccess(const FString& AccessToken, const FString& Resource)
{
	FMcpCapabilityPrincipal Principal;
	FString Hash;
	if (!AccessToken.StartsWith(TEXT("ewa_")) || !McpRemoteCrypto::TryHashOf(AccessToken, Hash))
	{
		return Principal;
	}
	FState& S = State();
	FScopeLock Lock(&S.Mutex);
	EnsureLoadedLocked(S);
	const FAccess* Access = S.Access.Find(Hash);
	FMcpRemoteGrant* Grant = Access && !Access->Expires.Passed() ? S.Grants.Find(Access->GrantId) : nullptr;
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
