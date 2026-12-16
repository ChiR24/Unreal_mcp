#pragma once

#include "CoreMinimal.h"

/** Remote access as the settings, the ENGINEWIRE_REMOTE_URL environment variable and the running tunnel have it now. */
struct FMcpRemoteConfig
{
	bool bEnabled = false;       // asked for and usable: remote clients on and a valid public address
	bool bAsked = false;         // remote clients allowed (saved, or for this run), usable now or not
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
	int64 Edits = 0;             // settings edits seen (both settings objects): what failed is tried again after one
	FString Problem;             // why remote access is off although it was asked for (or allowed only in the project's
	                             // settings, not on this machine); empty otherwise

	/** The protected resource: the MCP endpoint every token is bound to. */
	FString ResourceUrl() const { return Origin + TEXT("/mcp"); }
};

namespace McpRemoteConfig
{
	/** The configuration now; rebuilt after an edit of either settings object, a new tunnel address, or another native
	 *  MCP port, cheap otherwise. */
	FMcpRemoteConfig Get();

	/** Called after each edit of the settings (Project Settings, the Connect AI Apps window). An edit that leaves remote
	 *  clients not allowed (Allow Remote Clients off, and not on for this run) ends every connect link not used yet. */
	void NoteSettingsEdited();

	/** Called once when the editor starts serving: ENGINEWIRE_REMOTE_URL set to a URL allows remote clients for this run
	 *  only (Allow Remote Clients For This Run, never saved), and leaves the saved Allow Remote Clients as it is, so no
	 *  settings save made during the run can carry it into the next start. Calls CarryOverEarlierUse. */
	void ApplyEnvironment();

	/** Before each machine had a switch, Allow Remote Clients alone switched remote access on. Where it is on and this
	 *  machine has no record yet, remote access used here before (apps signed in or registered, or the built-in tunnel's
	 *  files, all in Saved/MCP) counts as switched on; without that, the Output Log says where to switch it on. */
	void CarryOverEarlierUse();

	/** Whether remote access was switched on on this machine. Allow Remote Clients is saved in the project's
	 *  DefaultGame.ini, which source control gives every teammate, so it lets cloud apps in only where someone switched
	 *  remote access on in this editor (Project Settings, Tools > Connect AI Apps). A file in Saved/MCP, which source
	 *  control leaves out, records that. ENGINEWIRE_REMOTE_URL needs no such switch: it is set on this machine. */
	bool IsOnForThisMachine();

	/** Records the owner's switch on this machine. When the record could not be written, the switch holds for this run only:
	 *  what to tell the owner then, else empty. */
	FString SetOnForThisMachine(bool bOn);

	/** While a test holds the remote access settings changed for a moment (FSettingsTestScope), the transport ends no
	 *  app's sessions, streams or tasks for it: a test run in the owner's editor leaves the owner's apps as they were. */
	bool SettingsUnderTest();

#if WITH_DEV_AUTOMATION_TESTS
	/** For a test that changes the remote access settings across frames, until the scope ends: see SettingsUnderTest. */
	class FSettingsTestScope
	{
	public:
		FSettingsTestScope();
		~FSettingsTestScope();
		UE_NONCOPYABLE(FSettingsTestScope);
	};

	/** For a test: Folder stands in for Saved/MCP as this machine's switch is read and written, until the scope ends;
	 *  then the switch is read afresh. */
	class FMachineFolderScope
	{
	public:
		explicit FMachineFolderScope(const FString& Folder);
		~FMachineFolderScope();
		UE_NONCOPYABLE(FMachineFolderScope);
	};
#endif

	/** The address the built-in tunnel was given (an origin), used when Public URL is empty; empty once it stops. */
	void SetTunnelOrigin(const FString& Origin);

	/** Parses an https origin (http only for a loopback host), with no path but "/", query, fragment or user info. A
	 *  port is digits only, 1-65535; the authority names it as a plain number, and not at all when it is the default. */
	bool ParsePublicUrl(const FString& In, FString& OutOrigin, FString& OutAuthority, FString& OutError);

	/** Parses Tunnel Server: an https origin, loopback included, since the built-in tunnel speaks only TLS to it. */
	bool ParseTunnelServer(const FString& In, FString& OutOrigin, FString& OutError);

	/** Whether a Host header names the public address (host case-insensitive, its port read as ParsePublicUrl reads
	 *  one, the default port optional). */
	bool HostMatches(const FString& HostHeader, const FMcpRemoteConfig& Config);

	/** Whether a request that reached the local door was meant for the remote door: it names the public address. A
	 *  direct client on this machine names a loopback public address too, so there only a forwarded request counts. */
	bool NamesRemoteDoor(const FString& HostHeader, bool bForwarded, const FMcpRemoteConfig& Config);

	/** Whether Path is an MCP endpoint on the remote door: /mcp, or /connect/<code>, the address an app that paired
	 *  through a connect link keeps (its sign-in is bound to it). */
	bool IsMcpPath(const FString& Path);

	/** The one connect link rule, for routing and for the request log: where a code starts in Path, just after the
	 *  first "/connect/" in any letter case, or INDEX_NONE. A connect link's path has it at its start. */
	int32 FindConnectCode(const FString& Path);

	/** Whether a Host header names this machine's loopback (localhost, 127.x.x.x, [::1]), with or without a port. What
	 *  follows the host is a port (1-65535) or nothing: "localhost:evil" and "[::1]evil.test" name no address, and
	 *  neither does an empty header. */
	bool IsLoopbackHost(const FString& HostHeader);

	/** Whether a header's name is one a proxy or tunnel adds for the client it forwards (Forwarded, Via, X-Forwarded-*,
	 *  X-Real-IP and the client-address headers of the common edges): a request that carries one did not come straight
	 *  from a client on this machine, whatever its peer address says. The value is never read. */
	bool IsForwardingHeader(const FString& Name);
}
