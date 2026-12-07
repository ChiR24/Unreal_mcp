#pragma once

// Remote access: cloud AI apps (ChatGPT, claude.ai, API agents) reach the editor's /mcp through a tunnel that forwards a
// public https address to the remote door, a second loopback listener. Everything on that door is from the internet: it
// signs in with OAuth 2.1 (this module is the authorization server) or sends a scoped token, never the capability token.

#include "CoreMinimal.h"
#include "Foundation/McpCapabilityPrincipal.h"

class FJsonObject;

DECLARE_LOG_CATEGORY_EXTERN(LogMcpRemoteAccess, Log, All);

struct FParsedHttpRequest;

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
	 *  connection. Scopes nest: the previous one comes back. */
	struct FScope
	{
		explicit FScope(bool bInRemote);
		~FScope();
		FScope(const FScope&) = delete;
		FScope& operator=(const FScope&) = delete;

		bool bRemote = false;
		FString Resource;   // the MCP endpoint this request names (origin + path): what its token must be bound to
		FScope* Previous = nullptr;
	};

	/** Whether the request this thread is handling came through the remote door. */
	bool IsRemoteRequest();
	/** Records the endpoint the current remote request names. */
	void SetResource(const FString& Resource);
	/** The endpoint the current remote request names; empty off the remote door. */
	FString CurrentResource();
	/** Logs a request from the internet the door answered itself (discovery, sign-in, a refusal ahead of /mcp), so the
	 *  owner can see whether an app reached the editor and where it stopped. A link's code is never logged. */
	void NoteAnswered(const FParsedHttpRequest& Request, int32 Status);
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

	/** Any https page may call the remote /mcp: its token is a header the page must hold, never a cookie. */
	bool IsAllowedRemoteOrigin(const FString& Origin);

	/** For an OAuth app's tool call refused for want of Scope: the WWW-Authenticate challenge that asks it to sign in again
	 *  with that scope (ChatGPT reads it from the result's _meta["mcp/www_authenticate"]). Empty for anyone else. */
	FString StepUpChallenge(const FMcpCapabilityPrincipal& Principal, const FString& Scope);

	/** manage_tools' remote access actions (get_remote_access, create_connect_link, list_remote_apps,
	 *  revoke_remote_app); null for any other action. The gate already required admin (and the elevated grant). */
	TSharedPtr<FJsonObject> ToolReply(const FString& Action, const TSharedPtr<FJsonObject>& Args);
}
