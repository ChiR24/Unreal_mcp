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
	bool bEarlierDocument = false;   // from a document fetched before, the current one could not be had: names no keys
	FString SecretHash;              // a self-registered confidential client's secret, as its SHA-256
	bool bSelfRegistered = false;    // its name is its own claim
	int64 RegisteredAt = 0;
};

namespace McpRemoteClients
{
	/** The app a client_id names: an https URL is fetched as its metadata document (cached 10 minutes; while it cannot be
	 *  fetched, the last one stands in, with bEarlierDocument), anything else must be a client registered here. False with OutError when it is neither, or its document is not valid; or, with
	 *  bOutTemporary, when the editor could not get its document now (the app should try again, not sign out). */
	bool Resolve(const FString& ClientId, FMcpRemoteClient& Out, FString& OutError, bool* bOutTemporary = nullptr);

	/** Authenticates a token request's client by its declared method, and only that one: none, a signed assertion
	 *  (private_key_jwt, RFC 7523, each assertion once, and only against the keys its current document names), or its
	 *  registered secret in the body (client_secret_post) or with HTTP Basic (client_secret_basic). A request that authenticates in more than one way is refused. */
	bool Authenticate(const FMcpRemoteClient& Client, const TMap<FString, FString>& Form, const FString& Authorization,
		FString& OutError, bool* bOutTemporary = nullptr);

	/** The client_id a token request names: its client_id, its HTTP Basic user, or its assertion's subject. */
	FString ClientIdOf(const TMap<FString, FString>& Form, const FString& Authorization);

	/** POST /oauth/register: Dynamic Client Registration (RFC 7591). */
	FMcpRemoteReply Register(const FParsedHttpRequest& Request);

	/** A client registered here; false when there is none by that id. */
	bool FindRegistered(const FString& ClientId, FMcpRemoteClient& Out);

	/** Text as the pages show it and the log writes it: at most MaxChars characters, each control character and line
	 *  break (C0, DEL, C1, U+2028, U+2029) turned into a space, trimmed. Whatever a caller sends stays one line. */
	FString PrintableText(const FString& Text, int32 MaxChars);

	/** A URL an app published, as the log writes it: PrintableText, at most 300 characters, without its query, fragment
	 *  and user info, any of which may hold a secret of the app's. */
	FString PrintableUrl(const FString& Url);

	/** A client's name as the pages show it and the log writes it: PrintableText, at most 100 characters. */
	FString PrintableName(const FString& Name);

	/** The client ids a live sign-in still renews with: those of the grants used within Sign-In Days. */
	TArray<FString> SignedInClients();

	/** A JSON document client ClientId publishes at Url (its metadata document, or its JWK set): from the cache when
	 *  fetched within MaxAgeSeconds (10 minutes at most), else fetched once for all the requests asking for it meanwhile,
	 *  within FMcpRemoteFetchBudget (anyone may name any public URL as a client_id). A failed fetch is answered from the
	 *  cache for 30 seconds. When none could be had now (bOutFetchFailed, with OutError, which never carries a fetch's
	 *  own words: the log does), the last document fetched within six hours, or null. */
	TSharedPtr<FJsonObject> FetchDocument(const FString& Url, const FString& ClientId, double MaxAgeSeconds, FString& OutError,
		bool& bOutFetchFailed);

	/** The registry of self-registered clients (McpRemoteRegistry.cpp). */
	struct FRegistry;
}

#if WITH_DEV_AUTOMATION_TESTS
/** For automation tests: while one lives, the client registry the calling thread registers into and finds clients in
 *  is an empty one of its own, written to File (by default a new file in the user's temporary folder). The editor's
 *  registry and Saved/MCP/remote-clients.json are neither read nor written through it, and other threads (the door's)
 *  keep the editor's registry meanwhile. However the test leaves its scope, its end gives the thread back the registry
 *  it had and deletes File. */
class FMcpRemoteTestClientRegistry
{
public:
	explicit FMcpRemoteTestClientRegistry(const FString& InFile = FString());
	~FMcpRemoteTestClientRegistry();
	FMcpRemoteTestClientRegistry(const FMcpRemoteTestClientRegistry&) = delete;
	FMcpRemoteTestClientRegistry& operator=(const FMcpRemoteTestClientRegistry&) = delete;

	/** Where this registry is written. */
	const FString& GetFile() const { return File; }

private:
	FString File;
	TUniquePtr<McpRemoteClients::FRegistry> Registry;
	McpRemoteClients::FRegistry* Previous = nullptr;
};
#endif
