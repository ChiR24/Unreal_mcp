// Copyright (c) 2025 EngineWire Contributors
#pragma once

// Matchmaking as the engine runs it: a host creates a session on the online subsystem (IOnlineSession::CreateSession)
// with its settings and advertised attributes; a player searches (FindSessions) with query settings, picks a result
// and resolves its connect string to travel to. Whether a player can find a host depends on rules that fail silently:
// a session is listed only while it is advertised (or a LAN match), has an open public slot after the host's own, and
// accepts joins once started; an attribute set DontAdvertise never reaches searchers; and some subsystems (Null) do
// not apply the query at all, so the game must filter results itself. The run reads the engine; the judge is pure.

#include "CoreMinimal.h"

class FJsonObject;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

namespace McpMatchmaking
{
// A second player joining the found session: through the session interface (JoinSession, the joined session's connect
// string), then a real client: another process of the game opening that address, watched from the host's net driver.
struct FJoin
{
	bool bAsked = false, bJoined = false, bLaunched = false, bConnected = false, bLoggedIn = false, bPawnGiven = false, bPawnAcknowledged = false;
	FString JoinResult, ConnectString, ClientAddress, Error;
	double LoginMs = 0.0;
	int32 ActorChannels = 0, PacketsFromClient = 0;
	TArray<FString> ClientLog;
};

// One matchmaking round as it ran.
struct FRound
{
	FString Subsystem;
	bool bCreated = false, bSearched = false, bFound = false, bAdvertise = true, bLan = true, bJoinInProgress = true, bConnect = false, bGamePort = false, bTimedOut = false, bInGame = false;
	int32 MaxPlayers = 0, OpenSlots = -1, Results = 0, ResultsOffQuery = 0, PingMs = -1;
	double CreateMs = 0.0, SearchMs = 0.0;
	FString ConnectString;
	// Attributes asked to advertise, the ones set DontAdvertise, and how each came back on the found session.
	TMap<FString, FString> Attributes;
	TArray<FString> Hidden, Missing, Mismatched;
	FJoin Join;
};

/** verdict, problems (create_failed, search_failed, not_joinable, not_found, attribute_not_advertised, attribute_mismatch, no_connect_string, no_game_port;
 *  with a join: join_failed, client_not_connected, client_not_logged_in, not_replicating), notes and the numbers. */
TSharedPtr<FJsonObject> Verify(const FRound& Round);

/** Why a session with these settings is not listed to searchers (empty when it is), as the subsystems decide. */
FString NotJoinableReason(const FRound& Round);

bool HandleTestMatchmaking(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpMatchmaking
