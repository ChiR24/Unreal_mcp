#pragma once

// The store's state, shared by McpRemoteStore.cpp (codes, tokens, grants) and McpRemoteStoreFile.cpp (sign-ins in
// progress, connect links, the owner-token limiter, and the grants file). Callers hold Mutex.

#include "CoreMinimal.h"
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

	struct FState
	{
		FCriticalSection Mutex;
		bool bLoaded = false;
		TMap<FString, FMcpRemotePending> Pending;  // by id
		TMap<FString, FCode> Codes;                // by SHA-256 of the code
		TMap<FString, FAccess> Access;             // by SHA-256 of the token
		TMap<FString, FMcpRemoteGrant> Grants;     // by id
		TMap<FString, FLink> Links;                // by SHA-256 of the link code
		TArray<double> OwnerFailures;
	};

	FState& State();

	inline int64 UnixNow()
	{
		return FDateTime::UtcNow().ToUnixTimestamp();
	}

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
