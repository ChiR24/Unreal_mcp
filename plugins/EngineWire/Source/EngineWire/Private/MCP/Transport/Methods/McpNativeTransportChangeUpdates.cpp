// The updates of ue://changes to those who subscribed to it (McpNativeTransportListen.cpp), sent from the keepalive
// thread when the change journal moves as the subscriber sees it (a caller held to paths, only with changes inside
// them): at most one per stream a second. A subscription is held to its session's grant as it is at each update, not as
// it was when it began.

#include "MCP/Transport/McpNativeTransportPrivate.h"

#include "Core/Journal/McpChangeJournal.h"
#include "MCP/Resources/McpResourceCatalog.h"

namespace
{
// Whether ue://changes reads otherwise for this subscriber than when it last heard (then it hears of it now): the journal
// moved inside Prefixes, those its session is held to now, or it is held to others than then, whose moves are a count of
// their own and compare with nothing it heard. Null: its session may not be told of it now.
bool HeardMove(FMcpChangesHeard& Heard, const TArray<FString>* Prefixes)
{
	if (!Prefixes)
	{
		return false;
	}
	const bool bHeldAnew = McpCapabilityPrincipal::PrefixSetKey(*Prefixes) != McpCapabilityPrincipal::PrefixSetKey(Heard.Prefixes);
	const int64 Moves = McpChangeJournal::MovesFor(*Prefixes);
	if (!bHeldAnew && Moves == Heard.Moves)
	{
		return false;
	}
	Heard.Prefixes = *Prefixes;
	Heard.Moves = Moves;
	return true;
}

FString ChangesUpdated(const TSharedPtr<FJsonValue>& ListenId)
{
	const TSharedPtr<FJsonObject> Params = MakeShared<FJsonObject>();
	Params->SetStringField(TEXT("uri"), McpResourceCatalog::ChangesUri());
	return McpStreamNotification(TEXT("notifications/resources/updated"), Params, ListenId);
}
} // namespace

void FMcpNativeTransport::SweepChangeNotifications()
{
	// Each subscriber hears of its own journal: one held to paths only of changes inside them (HeardMove). The paths are
	// its session's as its last request brought them (VerifySessionPrincipal), read outside the locks below. One whose
	// authority changed since (a narrowed profile, a replaced token file) hears nothing until its next request brings the
	// new one, as with log events (LogEventRecipients), and then of all it missed.
	TMap<FString, TArray<FString>> Held;
	{
		FScopeLock Lock(&LogEventSubscriptionsMutex);
		for (const TPair<FString, FMcpChangesHeard>& Heard : ChangesSubscribedSessions)
		{
			Held.Add(Heard.Key);
		}
	}
	{
		FScopeLock Lock(&NotificationStreamsMutex);
		for (const auto& [StreamId, Stream] : NotificationStreams)
		{
			if (Stream.IsValid() && Stream->bListenChanges)
			{
				Held.Add(Stream->SessionId);
			}
		}
	}
	if (Held.IsEmpty())
	{
		return;
	}
	const uint32 Authority = McpCapabilityPrincipal::StatAuthorityRevision(*GetDefault<UEngineWireSettings>());
	for (auto It = Held.CreateIterator(); It; ++It)
	{
		const FMcpCapabilityPrincipal Principal = GetSessionPrincipal(It.Key());
		if (Principal.AuthorityRevision != Authority || !Principal.IsScopeAuthorized(EMcpCapabilityScope::Read))
		{
			It.RemoveCurrent();
			continue;
		}
		It.Value() = Principal.AllowedPathPrefixes;
	}

	TSet<FString> DueSessions;
	{
		FScopeLock Lock(&LogEventSubscriptionsMutex);
		for (TPair<FString, FMcpChangesHeard>& Heard : ChangesSubscribedSessions)
		{
			if (HeardMove(Heard.Value, Held.Find(Heard.Key)))
			{
				DueSessions.Add(Heard.Key);
			}
		}
	}
	TArray<TPair<TSharedPtr<FNotificationStream>, FString>> Sends;
	{
		FScopeLock Lock(&NotificationStreamsMutex);
		for (const auto& [StreamId, Stream] : NotificationStreams)
		{
			if (!Stream.IsValid() || !Stream->bReady.load() || Stream->bMarkedForRemoval.load())
			{
				continue;
			}
			if (Stream->ListenId.IsValid())
			{
				if (Stream->bListenChanges && HeardMove(Stream->Changes, Held.Find(Stream->SessionId)))
				{
					Sends.Emplace(Stream, ChangesUpdated(Stream->ListenId));
				}
			}
			else if (DueSessions.Contains(Stream->SessionId))
			{
				Sends.Emplace(Stream, ChangesUpdated(nullptr));
			}
		}
	}
	for (const TPair<TSharedPtr<FNotificationStream>, FString>& Send : Sends)
	{
		if (WriteNotificationEvent(*Send.Key, Send.Value))
		{
			TouchSession(Send.Key->SessionId);
		}
		else
		{
			Send.Key->bMarkedForRemoval.store(true);
		}
	}
}
