#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "MCP/RemoteAccess/McpRemoteAccess.h"

struct FParsedHttpRequest;

/** An app that may sign in: one that publishes its metadata at its client_id URL (OAuth Client ID Metadata Document,
 *  ChatGPT's and Claude's way), or one that registered itself here (RFC 7591). */
struct FMcpRemoteClient
{
	FString ClientId;
	FString Name;                    // client_name, or the client_id's host when it gave none
	TArray<FString> RedirectUris;
	FString AuthMethod;              // none, private_key_jwt, client_secret_post or client_secret_basic
	TSharedPtr<FJsonObject> Jwks;    // the keys a private_key_jwt client signs with, inline
	FString JwksUri;                 // or where they are published
	FString SecretHash;              // a self-registered confidential client's secret, as its SHA-256
	bool bSelfRegistered = false;    // its name is its own claim
	int64 RegisteredAt = 0;
};

namespace McpRemoteClients
{
	/** The app a client_id names: an https URL is fetched as its metadata document (cached 10 minutes), anything else
	 *  must be a client registered here. False with OutError when it is neither, or its document is not valid. */
	bool Resolve(const FString& ClientId, FMcpRemoteClient& Out, FString& OutError);

	/** Authenticates a token request's client by its declared method, and only that one: none, a signed assertion
	 *  (private_key_jwt, RFC 7523, each assertion once), or its registered secret in the body (client_secret_post) or
	 *  with HTTP Basic (client_secret_basic). A request that authenticates in more than one way is refused. */
	bool Authenticate(const FMcpRemoteClient& Client, const TMap<FString, FString>& Form, const FString& Authorization,
		FString& OutError);

	/** The client_id a token request names: its client_id, its HTTP Basic user, or its assertion's subject. */
	FString ClientIdOf(const TMap<FString, FString>& Form, const FString& Authorization);

	/** POST /oauth/register: Dynamic Client Registration (RFC 7591). */
	FMcpRemoteReply Register(const FParsedHttpRequest& Request);

	/** Takes one fetch from the budget sign-ins share (30 a minute): anyone may name any public URL as a client_id. */
	bool TakeFetchBudget();

	/** A client registered here; false when there is none by that id. */
	bool FindRegistered(const FString& ClientId, FMcpRemoteClient& Out);

	/** A client's name as the pages show it and the log writes it: at most 100 characters, each control character and
	 *  line break (C0, DEL, C1, U+2028, U+2029) turned into a space, trimmed. Whatever an app calls itself stays one line. */
	FString PrintableName(const FString& Name);
}
