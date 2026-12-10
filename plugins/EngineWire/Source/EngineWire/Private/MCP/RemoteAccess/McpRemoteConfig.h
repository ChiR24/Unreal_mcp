#pragma once

#include "CoreMinimal.h"

/** Remote access as the settings, the ENGINEWIRE_REMOTE_URL environment variable and the running tunnel have it now. */
struct FMcpRemoteConfig
{
	bool bEnabled = false;       // asked for and usable: remote clients on and a valid public address
	FString Origin;              // scheme://host[:port], host lower-case, no path: the OAuth issuer
	FString Authority;           // host[:port] as a Host header names it, the default port left out
	int32 Port = 0;              // the remote door's loopback port
	bool bTunnel = false;        // the built-in tunnel should run (remote access asked for, no Public URL of its own)
	FString TunnelApi;           // its server's origin
	bool bOAuth = false;
	bool bDynamicRegistration = false;
	bool bScopedTokens = false;
	int32 AccessTokenSeconds = 3600;
	int64 SignInSeconds = 30 * 86400;
	FString Problem;             // why remote access is off although it was asked for; empty otherwise

	/** The protected resource: the MCP endpoint every token is bound to. */
	FString ResourceUrl() const { return Origin + TEXT("/mcp"); }
};

namespace McpRemoteConfig
{
	/** The configuration now; rebuilt after a settings edit or a new tunnel address, cheap otherwise. */
	FMcpRemoteConfig Get();

	/** Called after each edit of the settings (Project Settings, the Connect AI Apps window). An edit that leaves Allow
	 *  Remote Clients off ends every connect link not used yet. */
	void NoteSettingsEdited();

	/** Called once when the editor starts serving: ENGINEWIRE_REMOTE_URL set to a URL switches Allow Remote Clients on
	 *  for this run (not saved), so the switch shows it and switching it off still turns remote access off. */
	void ApplyEnvironment();

	/** The address the built-in tunnel was given (an origin), used when Public URL is empty; empty once it stops. */
	void SetTunnelOrigin(const FString& Origin);

	/** Parses an https origin (http only for a loopback host), with no path but "/", query, fragment or user info. */
	bool ParsePublicUrl(const FString& In, FString& OutOrigin, FString& OutAuthority, FString& OutError);

	/** Whether a Host header names the public address (host case-insensitive, the default port optional). */
	bool HostMatches(const FString& HostHeader, const FMcpRemoteConfig& Config);

	/** Whether Path is an MCP endpoint on the remote door: /mcp, or /connect/<code>, the address an app that paired
	 *  through a connect link keeps (its sign-in is bound to it). */
	bool IsMcpPath(const FString& Path);

	/** Whether a Host header names this machine's loopback (localhost, 127.x.x.x, [::1]), with or without a port. */
	bool IsLoopbackHost(const FString& HostHeader);
}
