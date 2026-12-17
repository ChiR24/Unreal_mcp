#pragma once

// The store's state, shared by McpRemoteStore.cpp (codes, access tokens, grants), McpRemoteRefresh.cpp (minting and
// refresh rotation), McpRemoteSignIns.cpp (sign-ins in progress, connect links, the owner-token limiter) and
// McpRemoteStoreFile.cpp (the grants file). Callers hold Mutex.

#include "CoreMinimal.h"
#include "Internationalization/LocKeyFuncs.h"
#include "MCP/RemoteAccess/OAuth/McpRemoteStore.h"
#include "Misc/DateTime.h"
#include "Misc/ScopeLock.h"

namespace McpRemoteStoreDetail
{
	constexpr double PendingLifeSeconds = 600.0;   // a sign-in in progress lasts 10 minutes

	struct FCode
	{
		FString ClientId;
		FString ClientName;
		FString RedirectUri;
		bool bRedirectUriGiven = false;  // the authorization request named RedirectUri: the exchange must repeat it
		FString Challenge;
		FString Resource;
		FString ApprovedBy;
		FMcpRemoteChoice Choice;
		double ExpiresAt = 0.0;
		bool bUsed = false;
		FString GrantId;     // the grant its first use made: revoked if the code comes again
	};

	struct FAccess
	{
		FString GrantId;
		TArray<FString> Scopes;
		double ExpiresAt = 0.0;
	};

	struct FLink
	{
		FMcpRemoteChoice Choice;
		double ExpiresAt = 0.0;
	};

	// Codes, token hashes and ids are base64url, where case matters: keys compare exactly (an FString key ignores case).
	template <typename ValueType>
	using TExactMap = TMap<FString, ValueType, FDefaultSetAllocator, FLocKeyMapFuncs<ValueType>>;

	struct FState
	{
		FCriticalSection Mutex;
		bool bLoaded = false;
		FString FilePath;                      // the grants file; empty: Saved/MCP/remote-access.json
		TExactMap<FMcpRemotePending> Pending;  // by id
		TExactMap<FCode> Codes;                // by SHA-256 of the code
		TExactMap<FAccess> Access;             // by SHA-256 of the token
		TExactMap<FMcpRemoteGrant> Grants;     // by id
		TExactMap<FMcpRemoteGrant> Revoked;    // signed out, while the grants file may still hold them: by id
		TExactMap<FLink> Links;                // by SHA-256 of the link code
		TArray<double> OwnerFailures;
	};

	/** The owner's state, or the test store an FTestScope put in its place on this thread. */
	FState& State();
#if WITH_DEV_AUTOMATION_TESTS
	/** The test store in place of the owner's on this thread; null outside an FTestScope. */
	McpRemoteStore::FTestStore*& TestStoreSlot();
#endif

	inline int64 UnixNow()
	{
		return FDateTime::UtcNow().ToUnixTimestamp();
	}

	inline bool Refuse(FMcpRemoteTokenError& Out, FMcpRemoteTokenError::EKind Kind, const FString& Text)
	{
		Out.Kind = Kind;
		Out.Text = Text;
		return false;
	}

	/** Whether an approval may hold Choice: scopes, each read, write or destructive once, and folders each one already
	 *  in McpRemoteStore::ParsePaths' clean form. */
	bool IsApprovable(const FMcpRemoteChoice& Choice);
	/** Reads the grants file once; expired grants are dropped. */
	void EnsureLoadedLocked(FState& S);
	/** Writes Grants to the grants file (atomically: a temporary file moved over it); true when it did. When it cannot
	 *  while the file may still hold a revoked grant, the file is deleted instead, so no restart brings that grant back
	 *  (the apps still signed in then sign in again, unless a later save succeeds first). Either empties Revoked. */
	bool SaveLocked(FState& S);
	/** Takes a grant and every access token it issued out of use, then saves: true when no restart can bring it back.
	 *  Until then it waits in Revoked, and revoking it again tries again. The id is a copy: callers pass the key or the
	 *  Id field of the very grant this removes, and a reference to it would dangle once the grant is gone. */
	bool RevokeGrantLocked(FState& S, FString GrantId);
	/** Ends every access token a grant issued. */
	void DropAccessLocked(FState& S, const FString& GrantId);
	/** Takes the longest unused grants beyond 256 out (never Keep) and returns them unsaved: the caller saves, then
	 *  drops their access tokens, or puts them back when the save failed. */
	TArray<FMcpRemoteGrant> TrimGrantsLocked(FState& S, const FString& Keep);
	/** Makes room for the sign-in New as McpRemoteStore::AddPending says: false when none may go for it. */
	bool MakeSignInRoomLocked(FState& S, const FMcpRemotePending& New);
	/** Ends expired access tokens, and codes 10 minutes past their life. */
	void SweepTokensLocked(FState& S);
	/** New tokens for a grant: an access token, kept by its hash (OutAccessHash), and a signed refresh token rotated in.
	 *  Grant changes only when it returns true; the caller saves, and takes both back when the save fails. */
	bool MintLocked(FState& S, FMcpRemoteGrant& Grant, const TArray<FString>& Scopes, FMcpRemoteTokens& Out,
		FString& OutAccessHash);
}
