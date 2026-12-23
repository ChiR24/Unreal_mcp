#include "Transport/Connection/McpConnectionManagerPrivate.h"

#include "Core/Journal/McpChangeJournal.h"

namespace
{
// A drag in the viewport moves the journal every frame: one event a second carries the latest cursor.
constexpr double ChangesPushIntervalSeconds = 1.0;
}

void FMcpConnectionManager::FlushChangesUpdate()
{
	const uint64 Seq = McpChangeJournal::LatestSeq();
	const double Now = FPlatformTime::Seconds();
	const bool bEveryDue = Seq != LastChangesSeq && Now - LastChangesPushTime >= ChangesPushIntervalSeconds;
	if (bEveryDue)
	{
		LastChangesSeq = Seq;
		LastChangesPushTime = Now;
	}

	// Only a principal that may read hears that something changed, as only it may ask what. One held to paths hears of
	// changes inside them alone, with its own cursor, on its own clock: what other teams change neither tells it nor
	// moves when it is told. One whose authority changed since it authenticated (a narrowed profile, a replaced token
	// file) hears nothing until it authenticates again, as its request is refused (AuthorizeAutomationRequest).
	TOptional<uint32> Authority;
	const auto IsCurrent = [&Authority](const FMcpCapabilityPrincipal& Principal)
	{
		// Looked up only when a socket is due, once: this runs every tick.
		if (!Authority.IsSet())
		{
			Authority = McpCapabilityPrincipal::StatAuthorityRevision(*GetDefault<UEngineWireSettings>());
		}
		return Principal.AuthorityRevision == Authority.GetValue();
	};
	TArray<TSharedPtr<FMcpBridgeWebSocket>> Targets;
	TArray<TPair<TSharedPtr<FMcpBridgeWebSocket>, TArray<FString>>> HeldTargets;
	{
		FScopeLock Lock(&AuthSocketsMutex);
		TSet<FMcpBridgeWebSocket*> Held;
		for (const TSharedPtr<FMcpBridgeWebSocket>& Sock : ActiveSockets)
		{
			const FMcpCapabilityPrincipal* Principal = Sock.IsValid() ? SocketPrincipals.Find(Sock.Get()) : nullptr;
			if (!Principal || !Sock->IsConnected() || !AuthenticatedSockets.Contains(Sock.Get()) ||
				!Principal->IsScopeAuthorized(EMcpCapabilityScope::Read))
			{
				continue;
			}
			if (!Principal->IsPathRestricted())
			{
				if (bEveryDue && IsCurrent(*Principal))
				{
					Targets.Add(Sock);
				}
				continue;
			}
			Held.Add(Sock.Get());
			FHeldChangesHeard& Heard = HeldChangesHeard.FindOrAdd(Sock.Get());
			const int64 Moves = McpChangeJournal::MovesFor(Principal->AllowedPathPrefixes);
			if (Moves != Heard.Moves && Now - Heard.Time >= ChangesPushIntervalSeconds)
			{
				Heard.Time = Now;
				if (IsCurrent(*Principal))
				{
					Heard.Moves = Moves;
					HeldTargets.Emplace(Sock, Principal->AllowedPathPrefixes);
				}
			}
		}
		for (auto It = HeldChangesHeard.CreateIterator(); It; ++It)
		{
			if (!Held.Contains(It.Key()))
			{
				It.RemoveCurrent();
			}
		}
	}

	if (Targets.Num() > 0)
	{
		const TSharedRef<FJsonObject> Payload = MakeShared<FJsonObject>();
		Payload->SetStringField(TEXT("changesCursor"), McpChangeJournal::LatestCursor());
		McpSendAutomationEvent(TEXT("changes_moved"), Payload, Targets);
	}
	for (const TPair<TSharedPtr<FMcpBridgeWebSocket>, TArray<FString>>& Each : HeldTargets)
	{
		const TSharedRef<FJsonObject> Payload = MakeShared<FJsonObject>();
		Payload->SetStringField(TEXT("changesCursor"), McpChangeJournal::LatestCursorFor(Each.Value));
		McpSendAutomationEvent(TEXT("changes_moved"), Payload, {Each.Key});
	}
}
