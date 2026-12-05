// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Matchmaking/McpMatchmaking.h"

#if MCP_HAS_ONLINE_SESSIONS
#include "Interfaces/OnlineSessionInterface.h"

class UWorld;

namespace McpMatchmaking
{
/**
 * A second player joins Result: the searcher's session interface joins it (JoinSession) and resolves the joined
 * session's connect string, a client process of the game (this editor's executable, -game) opens that address, and the
 * host game's net driver is watched for its connection: connected, logged in (a PlayerController), and replicating (the
 * server has actor channels open to it, packets keep coming from it, and it acknowledged the pawn the server gave it,
 * a round trip only a client receiving replication makes). The client is then closed and the joined session left.
 * Done is called once, when it ends or Seconds pass.
 */
void RunJoin(IOnlineSessionPtr Sessions, const FOnlineSessionSearchResult& Result, UWorld* Game, double Seconds, FJoin& Out, TFunction<void()> Done);

/** Reads join and joinTimeoutSeconds into Out (a join asked outside Play is refused there, with its reason); the seconds. */
double AskJoin(const TSharedPtr<FJsonObject>& Payload, bool bInGame, FJoin& Out);
} // namespace McpMatchmaking
#endif
