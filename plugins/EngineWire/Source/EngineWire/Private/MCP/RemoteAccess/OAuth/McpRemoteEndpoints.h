#pragma once

#include "CoreMinimal.h"
#include "MCP/RemoteAccess/McpRemoteAccess.h"

struct FMcpRemoteClient;
struct FMcpRemoteConfig;
struct FMcpRemotePending;
struct FParsedHttpRequest;

// The authorization server's endpoints (OAuth 2.1 with PKCE, RFC 8707 resources, RFC 9207 iss), each answering one
// request on the remote door.
namespace McpRemoteEndpoints
{
	/** GET /oauth/authorize: a sign-in through a live connect link is approved at once; any other shows the approval page. */
	FMcpRemoteReply Authorize(const FParsedHttpRequest& Request);
	/** POST /oauth/decide: the approval page's answer (ask in the editor, the owner's capability token where it is taken
	 *  (TakesOwnerToken), or deny). */
	FMcpRemoteReply Decide(const FParsedHttpRequest& Request);
	/** GET /oauth/wait: the page that waits for the click in the editor, then returns to the app. */
	FMcpRemoteReply Wait(const FParsedHttpRequest& Request);
	/** POST /oauth/token: authorization_code and refresh_token grants. */
	FMcpRemoteReply Token(const FParsedHttpRequest& Request);
	/** POST /oauth/revoke (RFC 7009). */
	FMcpRemoteReply Revoke(const FParsedHttpRequest& Request);

	/** Takes one of the approval notifications the editor shows (3 a minute, and one a minute for each app, since anyone
	 *  who can reach the address can ask for one) for Pending: false with OutWhyNot, for the sign-in page and the log,
	 *  when none can be shown now or the editor has no window. */
	bool TakeOwnerNotification(const FMcpRemotePending& Pending, FString& OutWhyNot);
	/** Gives back a notification taken for Pending and not shown, so the app may ask for another at once. */
	void GiveBackOwnerNotification(const FMcpRemotePending& Pending);

	/** Whether the approval page takes the owner's capability token: only where TLS ends in the editor (the built-in
	 *  tunnel). Behind a Public URL it ends at the owner's tunnel or proxy, which would see the all-powerful token. */
	bool TakesOwnerToken();

	/** Shows the owner a notification in the editor, with the sign-in's code, to approve or deny it. Call it with a
	 *  notification taken (TakeOwnerNotification). */
	void AskOwnerInEditor(const FMcpRemotePending& Pending);
}

// The HTML pages of the sign-in, built without script (the pages' policy allows none).
namespace McpRemotePages
{
	FString Consent(const FMcpRemotePending& Pending, bool bSelfRegistered, const FString& Error);
	FString Waiting(const FMcpRemotePending& Pending);
	FString Message(const FString& Title, const FString& Text);
	FString Home(const FMcpRemoteConfig& Config);
	/** Turns a browser's GET of a link or the MCP address (Accept: text/html) into a page that says what it is for. */
	void ShowToBrowser(const FParsedHttpRequest& Request, FMcpRemoteReply& Reply);
}
