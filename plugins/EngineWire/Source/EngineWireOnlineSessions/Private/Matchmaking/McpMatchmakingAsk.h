// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Matchmaking/McpMatchmaking.h"

#if MCP_HAS_ONLINE_SESSIONS
#include "OnlineSessionSettings.h"

namespace McpMatchmaking
{
/** The setting each round advertises with its own id, so the searcher picks the round's session out of the results. */
extern const FName RoundKey;

/**
 * Reads the round asked for from the payload: maxPlayers, lan (default on Null), advertise, joinInProgress,
 * hiddenAttributes, attributes and query. Fills Round with what was asked, Settings with the host's session settings
 * (the round id advertised under RoundKey, a hidden attribute set DontAdvertise), and Query with what the searcher
 * filters on: the attributes, unless a query of its own is given.
 */
void AskRound(const TSharedPtr<FJsonObject>& Payload, const FString& RoundId, FRound& Round, FOnlineSessionSettings& Settings, TMap<FName, FVariantData>& Query);
} // namespace McpMatchmaking
#endif
