#pragma once

#include "CoreMinimal.h"
#include "Internationalization/LocKeyFuncs.h"
#include "Misc/Optional.h"

class FJsonObject;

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

/** The documents apps publish at URLs they name (client metadata documents, JWK sets), by URL exactly, with what the
 *  last fetch of each said. A document is answered while younger than the asker's life for it, and a failed fetch for 30
 *  seconds, so a URL that fails is not fetched again at once. While fetches fail, the last document fetched stays
 *  usable for up to six hours (LastGood): a short outage of an app's host, or the editor's own fetch limits, do not end
 *  its sign-ins. A full cache first lets go of entries past their life and failure; only when none is, the one used
 *  longest ago goes. */
class FMcpRemoteDocumentCache
{
public:
	static constexpr double FailedLifeSeconds = 30.0;
	static constexpr double LastGoodSeconds = 6.0 * 3600.0;

	explicit FMcpRemoteDocumentCache(double InLifeSeconds = 600.0, int32 InMaxEntries = 128)
		: LifeSeconds(InLifeSeconds), MaxEntries(InMaxEntries)
	{
	}

	/** Url's answer at Now (seconds), when it needs no fetch: true with the document fetched within MaxAge, or, after a
	 *  fetch that failed within FailedLifeSeconds, true with bOutFailed, that fetch's OutError and the LastGood document
	 *  (null when there is none). False when Url must be fetched. */
	bool Find(const FString& Url, double MaxAge, double Now, TSharedPtr<FJsonObject>& Out, FString& OutError,
		bool& bOutFailed);

	/** The last document fetched for Url, when that was within LastGoodSeconds of Now; null otherwise. */
	TSharedPtr<FJsonObject> LastGood(const FString& Url, double Now) const;

	/** Keeps what a fetch of Url said at Now: the document, or null and its Error (a document fetched before stays). */
	void Keep(const FString& Url, const TSharedPtr<FJsonObject>& Json, const FString& Error, double Now);

	int32 Num() const { return Entries.Num(); }

private:
	struct FEntry
	{
		TSharedPtr<FJsonObject> Json;   // the last document fetched; null when none was
		double FetchedAt = 0.0;
		bool bFailed = false;           // the last fetch failed
		FString Error;
		double FailedAt = 0.0;
		double UsedAt = 0.0;
	};

	double LifeSeconds;
	int32 MaxEntries;
	TMap<FString, FEntry, FDefaultSetAllocator, FLocKeyMapFuncs<FEntry>> Entries;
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
	 *  before, or its client has no room left (bOutNoRoom when the room all clients share is what is full). The time
	 *  is never taken as earlier than one seen before, so a wall clock set back cannot make an assertion whose marker
	 *  is gone pass again. */
	bool Take(const FString& ClientId, const FString& Jti, double Exp, const TOptional<double>& Nbf, int64 UnixNow,
		FString& OutError, bool* bOutNoRoom = nullptr);

	/** Live markers in all. */
	int32 Num() const { return Total; }

private:
	using FMarkers = TMap<FString, int64, FDefaultSetAllocator, FLocKeyMapFuncs<int64>>;   // jti -> exp, exactly

	FLimits Limits;
	TMap<FString, FMarkers, FDefaultSetAllocator, FLocKeyMapFuncs<FMarkers>> ByClient;   // by client_id, exactly
	int32 Total = 0;
	int64 Clock = 0;   // the latest time seen
};
