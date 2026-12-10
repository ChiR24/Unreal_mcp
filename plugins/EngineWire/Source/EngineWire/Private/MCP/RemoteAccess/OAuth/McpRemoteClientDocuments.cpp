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
constexpr double FailedFetchLifeSeconds = 30.0;
constexpr int32 MaxClientDocumentBytes = 16384;
constexpr int32 MaxClientDocuments = 128;
constexpr uint32 FetchWaitMilliseconds = 30000;

struct FClientDocument
{
	TSharedPtr<FJsonObject> Json;   // the last document fetched; null when none was
	double FetchedAt = 0.0;
	bool bFailed = false;           // the last fetch failed (a document fetched before it is kept)
	FString Error;
	double FailedAt = 0.0;
	double UsedAt = 0.0;
};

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
	TMap<FString, FClientDocument, FDefaultSetAllocator, FLocKeyMapFuncs<FClientDocument>> Documents;   // by URL, exactly
	TMap<FString, FDocumentFetchRef, FDefaultSetAllocator, FLocKeyMapFuncs<FDocumentFetchRef>> Fetches;  // by URL, exactly
	FMcpRemoteFetchBudget Budget;
};

FClientDocuments& ClientDocuments()
{
	static FClientDocuments Instance;
	return Instance;
}

// Url's cached answer when it is young enough: a document fetched within MaxAge, else a failure within
// FailedFetchLifeSeconds, so a URL that fails is not fetched again at once.
bool CachedDocumentLocked(FClientDocuments& D, const FString& Url, double MaxAge, double Now, TSharedPtr<FJsonObject>& Out,
	FString& OutError)
{
	FClientDocument* Found = D.Documents.Find(Url);
	if (!Found)
	{
		return false;
	}
	if (Found->Json.IsValid() && Found->FetchedAt + MaxAge > Now)
	{
		Out = Found->Json;
		OutError.Reset();
	}
	else if (Found->bFailed && Found->FailedAt + FailedFetchLifeSeconds > Now)
	{
		Out.Reset();
		OutError = Found->Error;
	}
	else
	{
		return false;
	}
	Found->UsedAt = Now;
	return true;
}

// Keeps a fetch's answer for Url. A full cache first lets go of entries past their life; only when none is, the entry
// used longest ago goes. Fresh entries of other apps are never cleared for it.
void KeepDocumentLocked(FClientDocuments& D, const FString& Url, const TSharedPtr<FJsonObject>& Json, const FString& Error,
	double Now)
{
	const bool bNew = !D.Documents.Contains(Url);
	for (auto It = D.Documents.CreateIterator(); It && bNew && D.Documents.Num() >= MaxClientDocuments; ++It)
	{
		const FClientDocument& Entry = It.Value();
		if ((!Entry.Json.IsValid() || Entry.FetchedAt + ClientDocumentLifeSeconds <= Now)
			&& (!Entry.bFailed || Entry.FailedAt + FailedFetchLifeSeconds <= Now))
		{
			It.RemoveCurrent();
		}
	}
	if (bNew && D.Documents.Num() >= MaxClientDocuments)
	{
		const FString* Oldest = nullptr;
		double OldestUse = 0.0;
		for (const TPair<FString, FClientDocument>& Pair : D.Documents)
		{
			if (!Oldest || Pair.Value.UsedAt < OldestUse)
			{
				Oldest = &Pair.Key;
				OldestUse = Pair.Value.UsedAt;
			}
		}
		D.Documents.Remove(FString(*Oldest));
	}
	FClientDocument& Entry = D.Documents.FindOrAdd(Url);
	Entry.UsedAt = Now;
	Entry.bFailed = !Json.IsValid();
	Entry.Error = Error;
	Entry.FailedAt = Now;
	if (Json.IsValid())
	{
		Entry.Json = Json;
		Entry.FetchedAt = Now;
	}
}
}

namespace McpRemoteClients
{
TSharedPtr<FJsonObject> FetchDocument(const FString& Url, const FString& ClientId, double MaxAgeSeconds, FString& OutError)
{
	FClientDocuments& D = ClientDocuments();
	TSharedPtr<FJsonObject> Json;
	{
		FScopeLock Lock(&D.Mutex);
		if (CachedDocumentLocked(D, Url, MaxAgeSeconds, FPlatformTime::Seconds(), Json, OutError))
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
		if (CachedDocumentLocked(D, Url, MaxAgeSeconds, Now, Json, OutError))
		{
			return Json;
		}
		if (const FDocumentFetchRef* Running = D.Fetches.Find(Url))
		{
			Fetch = *Running;
		}
		else if (!D.Budget.Take(bSignedIn, Now))
		{
			OutError = TEXT("too many client documents fetched in the last minute");
			return nullptr;
		}
		else
		{
			Fetch = D.Fetches.Add(Url, MakeShared<FDocumentFetch, ESPMode::ThreadSafe>());
			bFetchesItself = true;
		}
	}
	if (!bFetchesItself)
	{
		if (!Fetch->Done->Wait(FetchWaitMilliseconds))
		{
			OutError = TEXT("the document is still being fetched for another request");
			return nullptr;
		}
		OutError = Fetch->Error;
		return Fetch->Json;
	}
	FString Error;
	if (!McpRemoteHttp::FetchJson(Url, MaxClientDocumentBytes, Json, Error))
	{
		Json.Reset();
	}
	{
		FScopeLock Lock(&D.Mutex);
		KeepDocumentLocked(D, Url, Json, Error, FPlatformTime::Seconds());
		Fetch->Json = Json;
		Fetch->Error = Error;
		D.Fetches.Remove(Url);
	}
	Fetch->Done->Trigger();
	OutError = Error;
	return Json;
}
}
