#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Internationalization/LocKeyFuncs.h"
#include "MCP/RemoteAccess/OAuth/McpRemoteClients.h"

// The registry of apps that registered themselves (RFC 7591), kept in Saved/MCP/remote-clients.json: McpRemoteRegistry.cpp
// holds it and its file, McpRemoteRegister.cpp is the registration endpoint that fills it.

/** Registered clients by client_id, exactly (a client_id is base64url, where case matters). */
using FMcpRegisteredClients = TMap<FString, FMcpRemoteClient, FDefaultSetAllocator, FLocKeyMapFuncs<FMcpRemoteClient>>;

namespace McpRemoteRegistry
{
	enum class EAdded : uint8
	{
		Added,
		TooMany,    // 20 registrations in the last minute already
		Full,       // every one of the 64 kept is still needed by a live sign-in or one in progress
		NotSaved,   // the file could not be written: nothing changed
	};

	/** Adds a new client. At most 64 are kept: when full, the oldest registration no live sign-in renews with
	 *  (McpRemoteClients::SignedInClients) and no sign-in in progress names (McpRemoteStore::SigningInClients) makes
	 *  room. The registry with the new client is written to its file first, and takes
	 *  the place of the one in memory only once written, so a failed write leaves every registration as it was. */
	EAdded Add(const FMcpRemoteClient& Client);

	/** The registration to give up for a new one: the oldest whose client_id is not in Needed; empty when every one is. */
	FString Reclaimable(const FMcpRegisteredClients& Clients, const TArray<FString>& Needed);

	/** A client as RFC 7591 3.2.1 answers it: client_id, client_name, redirect_uris, token_endpoint_auth_method and
	 *  client_id_issued_at. */
	TSharedRef<FJsonObject> ClientJson(const FMcpRemoteClient& Client);

	/** Field Name as an array of at most 16 strings; empty when absent, and bOutValid false when present but not that. */
	TArray<FString> Strings(const FJsonObject& Object, const TCHAR* Name, bool& bOutValid);
}
