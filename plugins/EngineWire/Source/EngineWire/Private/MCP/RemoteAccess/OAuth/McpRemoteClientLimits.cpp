#include "MCP/RemoteAccess/OAuth/McpRemoteClientLimits.h"

#include "Dom/JsonObject.h"

bool FMcpRemoteDocumentCache::Find(const FString& Url, double MaxAge, double Now, TSharedPtr<FJsonObject>& Out,
	FString& OutError, bool& bOutFailed)
{
	FEntry* Found = Entries.Find(Url);
	if (!Found)
	{
		return false;
	}
	if (Found->Json.IsValid() && Found->FetchedAt + MaxAge > Now)
	{
		Out = Found->Json;
		OutError.Reset();
		bOutFailed = false;
	}
	else if (Found->bFailed && Found->FailedAt + FailedLifeSeconds > Now)
	{
		Out = LastGood(Url, Now);
		OutError = Found->Error;
		bOutFailed = true;
	}
	else
	{
		return false;
	}
	Found->UsedAt = Now;
	return true;
}

TSharedPtr<FJsonObject> FMcpRemoteDocumentCache::LastGood(const FString& Url, double Now) const
{
	const FEntry* Found = Entries.Find(Url);
	return Found && Found->Json.IsValid() && Found->FetchedAt + LastGoodSeconds > Now ? Found->Json : nullptr;
}

void FMcpRemoteDocumentCache::Keep(const FString& Url, const TSharedPtr<FJsonObject>& Json, const FString& Error,
	double Now)
{
	const bool bNew = !Entries.Contains(Url);
	for (auto It = Entries.CreateIterator(); It && bNew && Entries.Num() >= MaxEntries; ++It)
	{
		const FEntry& Entry = It.Value();
		if ((!Entry.Json.IsValid() || Entry.FetchedAt + LifeSeconds <= Now)
			&& (!Entry.bFailed || Entry.FailedAt + FailedLifeSeconds <= Now))
		{
			It.RemoveCurrent();
		}
	}
	if (bNew && Entries.Num() >= MaxEntries)
	{
		const FString* Oldest = nullptr;
		double OldestUse = 0.0;
		for (const TPair<FString, FEntry>& Pair : Entries)
		{
			if (!Oldest || Pair.Value.UsedAt < OldestUse)
			{
				Oldest = &Pair.Key;
				OldestUse = Pair.Value.UsedAt;
			}
		}
		Entries.Remove(FString(*Oldest));
	}
	FEntry& Entry = Entries.FindOrAdd(Url);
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

bool FMcpRemoteFetchBudget::Take(bool bSignedIn, double Now)
{
	All.RemoveAll([Now](double At) { return At + 60.0 <= Now; });
	Unknown.RemoveAll([Now](double At) { return At + 60.0 <= Now; });
	if (All.Num() >= PerMinute || (!bSignedIn && Unknown.Num() >= UnknownPerMinute))
	{
		return false;
	}
	All.Add(Now);
	if (!bSignedIn)
	{
		Unknown.Add(Now);
	}
	return true;
}

bool FMcpRemoteAssertionLedger::Take(const FString& ClientId, const FString& Jti, double Exp, const TOptional<double>& Nbf,
	int64 UnixNow, FString& OutError, bool* bOutNoRoom)
{
	if (bOutNoRoom)
	{
		*bOutNoRoom = false;
	}
	Clock = FMath::Max(Clock, UnixNow);
	const double Now = static_cast<double>(Clock);
	// RFC 7523 3: unexpired (30 seconds of skew), valid for at most 15 minutes, and not before its nbf. Written so a NaN
	// fails as well.
	if (!(Exp + 30.0 >= Now && Exp <= Now + 900.0) || (Nbf.IsSet() && !(Nbf.GetValue() <= Now + 30.0)))
	{
		OutError = TEXT("the assertion is expired, not yet valid, or valid for over 15 minutes");
		return false;
	}
	// A marker goes only once its assertion fails the check above at this time or any later one.
	for (auto Client = ByClient.CreateIterator(); Client; ++Client)
	{
		for (auto Marker = Client.Value().CreateIterator(); Marker; ++Marker)
		{
			if (Marker.Value() + 30 < Clock)
			{
				Marker.RemoveCurrent();
				--Total;
			}
		}
		if (Client.Value().Num() == 0)
		{
			Client.RemoveCurrent();
		}
	}
	FMarkers* Markers = ByClient.Find(ClientId);
	const int32 Held = Markers ? Markers->Num() : 0;
	if (Markers && Markers->Contains(Jti))
	{
		OutError = TEXT("this assertion was already used");
		return false;
	}
	if (Held >= Limits.PerClient)
	{
		OutError = TEXT("this client used too many assertions in the last 15 minutes");
		return false;
	}
	if (Total >= Limits.Ceiling || (Total >= Limits.Shared && Held >= Limits.Floor))
	{
		OutError = TEXT("too many assertions are in use right now; try again in a few minutes");
		if (bOutNoRoom)
		{
			*bOutNoRoom = true;
		}
		return false;
	}
	if (!Markers)
	{
		Markers = &ByClient.Add(ClientId);
	}
	// Rounded up, so the marker outlives the window by under a second rather than leaving it early.
	Markers->Add(Jti, static_cast<int64>(FMath::CeilToDouble(Exp)));
	++Total;
	return true;
}
