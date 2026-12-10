#pragma once

#include "CoreMinimal.h"
#include "Internationalization/LocKeyFuncs.h"
#include "Misc/Optional.h"

// The bookkeeping that holds what apps can cost the authorization server, apart from any I/O so a test can drive it
// with its own clock. It does not lock: its owner does.

/** Outbound fetches of client documents (metadata documents, JWK sets) in the last minute: 30 in all, whoever asks.
 *  Anyone may name any URL as a client_id, so documents of apps no live sign-in names (unknown apps) may take only 20 of
 *  them: the rest stay for apps the owner signed in, however many unknown ones are tried. */
class FMcpRemoteFetchBudget
{
public:
	explicit FMcpRemoteFetchBudget(int32 InPerMinute = 30, int32 InUnknownPerMinute = 20)
		: PerMinute(InPerMinute), UnknownPerMinute(InUnknownPerMinute)
	{
	}

	/** Takes one fetch at Now (seconds): false when the minute's fetches are spent, or, for an unknown app's document
	 *  (bSignedIn false), the unknown apps' share is. */
	bool Take(bool bSignedIn, double Now);

private:
	int32 PerMinute;
	int32 UnknownPerMinute;
	TArray<double> All;       // when each fetch of the last minute was taken
	TArray<double> Unknown;   // the ones of those for unknown apps
};

/** Signed client assertions already used (RFC 7523 3: each jti once). A marker is kept until its assertion's exp is 30
 *  seconds past, when the same time check refuses the assertion anyway, and is never dropped earlier to make room.
 *  Room is per client, so one client's assertions never take another's. */
class FMcpRemoteAssertionLedger
{
public:
	struct FLimits
	{
		int32 PerClient = 64;   // live markers one client may hold
		int32 Shared = 4096;    // past this many in all, only a client holding fewer than Floor is taken
		int32 Floor = 8;
		int32 Ceiling = 16384;  // never more than this many in all
	};

	FMcpRemoteAssertionLedger() = default;
	explicit FMcpRemoteAssertionLedger(const FLimits& InLimits) : Limits(InLimits) {}

	/** Takes one use of ClientId's assertion Jti, with its exp and its nbf when it has one, at wall-clock UnixNow (read
	 *  under the owner's lock): false with OutError when the assertion is outside its time window then, was used
	 *  before, or its client has no room left. The time is never taken as earlier than one seen before, so a wall
	 *  clock set back cannot make an assertion whose marker is gone pass again. */
	bool Take(const FString& ClientId, const FString& Jti, double Exp, const TOptional<double>& Nbf, int64 UnixNow,
		FString& OutError);

	/** Live markers in all. */
	int32 Num() const { return Total; }

private:
	using FMarkers = TMap<FString, int64, FDefaultSetAllocator, FLocKeyMapFuncs<int64>>;   // jti -> exp, exactly

	FLimits Limits;
	TMap<FString, FMarkers, FDefaultSetAllocator, FLocKeyMapFuncs<FMarkers>> ByClient;   // by client_id, exactly
	int32 Total = 0;
	int64 Clock = 0;   // the latest time seen
};
