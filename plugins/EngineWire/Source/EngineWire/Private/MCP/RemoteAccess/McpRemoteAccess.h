#pragma once

// Remote access: cloud AI apps (ChatGPT, claude.ai, API agents) reach the editor's /mcp through a tunnel that forwards a
// public https address to the remote door, a second loopback listener. Everything on that door is from the internet: it
// signs in with OAuth 2.1 (this module is the authorization server) or sends a scoped token, never the capability token.

#include "CoreMinimal.h"
#include "Foundation/McpCapabilityPrincipal.h"

class FJsonObject;

DECLARE_LOG_CATEGORY_EXTERN(LogMcpRemoteAccess, Log, All);

struct FParsedHttpRequest;
struct FMcpRemoteConfig;

/** A whole answer the remote door sends: every sign-in and metadata endpoint, and each refusal ahead of /mcp. */
struct FMcpRemoteReply
{
	int32 Status = 200;
	FString ContentType = TEXT("application/json");
	FString Body;
	TMap<FString, FString> Headers;
};

namespace McpRemoteDoor
{
	/** Marks the request this thread handles as remote (or not) until destroyed; the transport opens one around each
	 *  connection. Scopes nest: the previous one comes back. A remote request ends with one Output Log line that says
	 *  what came in (method, path, call), from which app, and what it was answered, so the owner can see whether an app
	 *  reached the editor and where it stopped. No secret is in it: no query, token, session id or connect link code. */
	struct FScope
	{
		explicit FScope(bool bInRemote);
		~FScope();
		FScope(const FScope&) = delete;
		FScope& operator=(const FScope&) = delete;

		bool bRemote = false;
		FString Resource;   // the MCP endpoint this request names (origin + path): what its token must be bound to
		FScope* Previous = nullptr;
		FString Request;    // method and path, as logged
		FString Call;       // the JSON-RPC method, and for a tool call its tool, operation and capability
		FString Caller;     // the principal the request acted as
		FString Streamed;   // the request id of a tool call whose result follows on its stream
		int32 Status = 0;   // the HTTP status the request was answered with; 0 while none was sent
		double StartedAt = 0.0;
	};

	/** Whether the request this thread is handling came through the remote door. */
	bool IsRemoteRequest();
	/** Records the endpoint the current remote request names. */
	void SetResource(const FString& Resource);
	/** The endpoint the current remote request names; empty off the remote door. */
	FString CurrentResource();
	/** What the current remote request's log line says: what came in, its JSON-RPC call, who sent it, its first answer,
	 *  and the request id its tool call streams its result under. Each does nothing off the remote door. */
	void NoteRequest(const FParsedHttpRequest& Request);
	void NoteCall(const FString& Method, const TSharedPtr<FJsonObject>& Params);
	void NoteCaller(const FMcpCapabilityPrincipal& Principal);
	void NoteStatus(int32 Status);
	void NoteStreamed(const FString& RequestId);
}

namespace McpRemoteAccess
{
	/** A request on the remote door: answered in OutReply (true), or an /mcp request let through (false) because its Bearer
	 *  token is a live remote principal; that token is then the request's CapabilityToken. */
	bool Route(FParsedHttpRequest& Request, FMcpRemoteReply& OutReply);

	/** A request on the local door that a tunnel or proxy sent there: refused in OutReply (true). */
	bool RefuseOnLocalDoor(const FParsedHttpRequest& Request, bool bTokenPresented, FMcpRemoteReply& OutReply);

	/** The principal a token stands for on the remote door: an OAuth access token, or a scoped token where allowed. Never
	 *  the capability token, and nobody for no token. */
	FMcpCapabilityPrincipal ResolvePrincipal(const FString& Token);

	/** Whether an app that came in through the remote door as Identity may still act under Config: remote clients still
	 *  allowed, and its way in still open (an OAuth app still signed in while OAuth sign-in is on, a scoped token while
	 *  scoped tokens are allowed). A public address missing for now (the built-in tunnel reconnecting) takes nothing away.
	 *  The transport ends the sessions, streams and calls of an app that may not (CleanupStaleRequests). */
	bool Admits(const FMcpRemoteConfig& Config, const FString& Identity);

	/** Whether the request about to run is one of an app that may no longer act (Admits): it was let in while the app
	 *  still might, and waited in the queue since. Any other caller's request may run. */
	bool MayNoLongerRun(const FString& RequestId);

	/** Any https page may call the remote /mcp: its token is a header the page must hold, never a cookie. */
	bool IsAllowedRemoteOrigin(const FString& Origin);

	/** manage_tools' remote access actions (get_remote_access, create_connect_link, list_remote_apps,
	 *  revoke_remote_app); null for any other action. The gate already required admin (and the elevated grant). */
	TSharedPtr<FJsonObject> ToolReply(const FString& Action, const TSharedPtr<FJsonObject>& Args);
}
