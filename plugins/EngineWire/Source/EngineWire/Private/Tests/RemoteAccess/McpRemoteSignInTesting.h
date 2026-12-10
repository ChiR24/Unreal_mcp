#pragma once

// What the sign-in tests share: an app's sign-in made the way the authorization server makes one, on whichever store is
// in place (each test puts a store of its own there with McpRemoteStore::FTestScope).

#include "CoreMinimal.h"
#include "MCP/RemoteAccess/OAuth/McpRemoteStore.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/Guid.h"

namespace McpRemoteSignInTest
{
// RFC 7636 Appendix B: this verifier's S256 challenge is that string, so the store's hash is checked against the RFC.
inline const TCHAR* const RfcVerifier = TEXT("dBjftJeZ4CVP-mB92K27uhbUJU1p1r_wW1gFWFOEjXk");
inline const TCHAR* const RfcChallenge = TEXT("E9Melhoa2OwvFrEMTJguCHaoeK1t8URWbuGJSstw-cM");
inline const TCHAR* const Redirect = TEXT("https://app.example.test/callback");

inline FString NewClientId()
{
	return FString::Printf(TEXT("https://app.example.test/%s/client.json"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
}

inline FMcpRemoteChoice ReadWriteIn(const TCHAR* Folder)
{
	FMcpRemoteChoice Choice;
	Choice.Scopes = { TEXT("read"), TEXT("write") };
	Choice.Paths = { Folder };
	return Choice;
}

/** A sign-in from ClientId, not yet approved; its id. bRedirectUriGiven: the authorization request named Redirect (else
 *  the client's only registered URI stood in for it). */
inline FString OpenSignIn(const FString& ClientId, const FString& Resource, bool bRedirectUriGiven = true)
{
	FMcpRemotePending Pending;
	Pending.ClientId = ClientId;
	Pending.ClientName = TEXT("Sign-in test app");
	Pending.RedirectUri = Redirect;
	Pending.bRedirectUriGiven = bRedirectUriGiven;
	Pending.State = TEXT("state-1");
	Pending.CodeChallenge = RfcChallenge;
	Pending.Resource = Resource;
	return McpRemoteStore::AddPending(Pending);
}

/** A sign-in approved with Choice; its authorization code, or empty when the store refused a step. */
inline FString ApprovedCode(const FString& ClientId, const FString& Resource, const FMcpRemoteChoice& Choice,
	bool bRedirectUriGiven = true)
{
	const FString Id = OpenSignIn(ClientId, Resource, bRedirectUriGiven);
	FMcpRemotePending Approved;
	if (Id.IsEmpty() || !McpRemoteStore::Approve(Id, TEXT("test"), Choice) || !McpRemoteStore::GetPending(Id, Approved))
	{
		return FString();
	}
	return Approved.Code;
}

/** A sign-in made the way an app makes one; false when a step was refused. */
inline bool SignedInAt(const FString& ClientId, const FString& Resource, FMcpRemoteTokens& Out)
{
	FMcpRemoteTokenError Error;
	return McpRemoteStore::RedeemCode(ApprovedCode(ClientId, Resource, ReadWriteIn(TEXT("/Game/RefreshTest"))), ClientId,
		Redirect, RfcVerifier, Resource, Out, Error);
}

inline bool HasGrantFor(const FString& ClientId)
{
	return McpRemoteStore::ListGrants().ContainsByPredicate([&ClientId](const FMcpRemoteGrant& Grant) { return Grant.ClientId == ClientId; });
}
}
#endif
