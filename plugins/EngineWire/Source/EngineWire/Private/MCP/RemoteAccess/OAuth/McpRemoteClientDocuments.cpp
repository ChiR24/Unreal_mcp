// The documents apps publish at URLs they name (OAuth Client ID Metadata Documents and JWK sets), fetched for the
// sign-in and token endpoints: cached, fetched once however many requests ask for the same URL at the same time, and
// charged to the editor's budget of such fetches, where unknown apps cannot take what signed-in apps need.
#include "MCP/RemoteAccess/OAuth/McpRemoteClients.h"

#include "HAL/Event.h"
#include "HAL/PlatformTime.h"
#include "Internationalization/LocKeyFuncs.h"
#include "MCP/RemoteAccess/Net/McpRemoteHttp.h"
#include "MCP/RemoteAccess/OAuth/McpRemoteClientLimits.h"
#include "Misc/ScopeLock.h"

namespace
{
constexpr double ClientDocumentLifeSeconds = 600.0;
constexpr int32 MaxClientDocumentBytes = 16384;
constexpr uint32 FetchWaitMilliseconds = 30000;
// What a requester is told when a document could not be fetched: never the fetch's own words, which would tell anyone
// on the internet which names resolve, and to what kind of address, from where the editor stands. The Output Log
// keeps them.
const TCHAR* const NotFetched = TEXT("it could not be fetched; try again shortly");

// A fetch under way: requests for the same URL wait for its answer instead of fetching again.
struct FDocumentFetch
{
	FEventRef Done{ EEventMode::ManualReset };
	TSharedPtr<FJsonObject> Json;
	FString Error;
};
using FDocumentFetchRef = TSharedRef<FDocumentFetch, ESPMode::ThreadSafe>;

struct FClientDocuments
{
	FCriticalSection Mutex;
	FMcpRemoteDocumentCache Cache{ ClientDocumentLifeSeconds };
	TMap<FString, FDocumentFetchRef, FDefaultSetAllocator, FLocKeyMapFuncs<FDocumentFetchRef>> Fetches;  // by URL, exactly
	FMcpRemoteFetchBudget Budget;
};

FClientDocuments& ClientDocuments()
{
	static FClientDocuments Instance;
	return Instance;
}

// A fetch that did not bring a document: Error for the requester, and the last good document when there is one.
TSharedPtr<FJsonObject> NotNow(FClientDocuments& D, const FString& Url, const FString& Error, FString& OutError,
	bool& bOutFetchFailed)
{
	OutError = Error;
	bOutFetchFailed = true;
	FScopeLock Lock(&D.Mutex);
	return D.Cache.LastGood(Url, FPlatformTime::Seconds());
}
}

namespace McpRemoteClients
{
TSharedPtr<FJsonObject> FetchDocument(const FString& Url, const FString& ClientId, double MaxAgeSeconds, FString& OutError,
	bool& bOutFetchFailed)
{
	FClientDocuments& D = ClientDocuments();
	TSharedPtr<FJsonObject> Json;
	bOutFetchFailed = false;
	{
		FScopeLock Lock(&D.Mutex);
		if (D.Cache.Find(Url, MaxAgeSeconds, FPlatformTime::Seconds(), Json, OutError, bOutFetchFailed))
		{
			return Json;
		}
	}
	// Read outside this lock: the grant store takes its own.
	const bool bSignedIn = SignedInClients().ContainsByPredicate(
		[&ClientId](const FString& Id) { return Id.Equals(ClientId, ESearchCase::CaseSensitive); });
	TSharedPtr<FDocumentFetch, ESPMode::ThreadSafe> Fetch;
	bool bFetchesItself = false;
	{
		FScopeLock Lock(&D.Mutex);
		const double Now = FPlatformTime::Seconds();
		if (D.Cache.Find(Url, MaxAgeSeconds, Now, Json, OutError, bOutFetchFailed))
		{
			return Json;
		}
		if (const FDocumentFetchRef* Running = D.Fetches.Find(Url))
		{
			Fetch = *Running;
		}
		else if (D.Budget.Take(bSignedIn, Now))
		{
			Fetch = D.Fetches.Add(Url, MakeShared<FDocumentFetch, ESPMode::ThreadSafe>());
			bFetchesItself = true;
		}
	}
	if (!Fetch.IsValid())
	{
		return NotNow(D, Url, TEXT("too many client documents were fetched in the last minute; try again shortly"), OutError,
			bOutFetchFailed);
	}
	if (!bFetchesItself)
	{
		if (!Fetch->Done->Wait(FetchWaitMilliseconds))
		{
			return NotNow(D, Url, TEXT("it is still being fetched for another request; try again shortly"), OutError,
				bOutFetchFailed);
		}
		if (!Fetch->Json.IsValid())
		{
			return NotNow(D, Url, Fetch->Error, OutError, bOutFetchFailed);
		}
		OutError.Reset();
		return Fetch->Json;
	}
	FString Detail;
	if (!McpRemoteHttp::FetchJson(Url, MaxClientDocumentBytes, Json, Detail))
	{
		Json.Reset();
		UE_LOG(LogMcpRemoteAccess, Warning, TEXT("Remote access: an app's document could not be fetched from %s: %s"),
			*PrintableText(Url, 300), *PrintableText(Detail, 300));
	}
	const FString Error = Json.IsValid() ? FString() : FString(NotFetched);
	{
		FScopeLock Lock(&D.Mutex);
		D.Cache.Keep(Url, Json, Error, FPlatformTime::Seconds());
		Fetch->Json = Json;
		Fetch->Error = Error;
		D.Fetches.Remove(Url);
	}
	Fetch->Done->Trigger();
	if (!Json.IsValid())
	{
		return NotNow(D, Url, Error, OutError, bOutFetchFailed);
	}
	OutError.Reset();
	return Json;
}
}
