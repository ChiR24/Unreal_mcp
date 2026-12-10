#pragma once

// The store's state, shared by McpRemoteStore.cpp (codes, tokens, grants) and McpRemoteStoreFile.cpp (sign-ins in
// progress, connect links, the owner-token limiter, and the grants file). Callers hold Mutex.

#include "CoreMinimal.h"
#include "Internationalization/LocKeyFuncs.h"
#include "MCP/RemoteAccess/OAuth/McpRemoteStore.h"
#include "Misc/DateTime.h"
#include "Misc/ScopeLock.h"

namespace McpRemoteStoreDetail
{
	struct FCode
	{
		FString ClientId;
		FString ClientName;
		FString RedirectUri;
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

	/** Whether an approval may hold Choice: scopes, each read, write or destructive once, and folders each one already
	 *  in McpRemoteStore::ParsePaths' clean form. */
	bool IsApprovable(const FMcpRemoteChoice& Choice);
	/** Reads the grants file once; expired grants are dropped. */
	void EnsureLoadedLocked(FState& S);
	/** Writes the grants file (atomically: a temporary file moved over it). */
	void SaveLocked(const FState& S);
	/** Drops a grant, every access token it issued, and saves. The id is a copy: callers pass the key or the Id field of
	 *  the very grant this removes, and a reference to it would dangle once the grant is gone. */
	void RevokeGrantLocked(FState& S, FString GrantId);
	/** Keeps at most 256 grants: the longest unused go first. */
	void TrimGrantsLocked(FState& S);
}
