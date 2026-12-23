#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "EngineWireRemoteAccessSettings.generated.h"

/**
 * Remote access: AI apps that run in the cloud (ChatGPT, claude.ai, an API agent) reach this editor through a tunnel
 * such as OpenTunnel or Cloudflare Tunnel that forwards a public https address to a port on this machine.
 *
 * Like the rest of EngineWire's security settings, these are yours to set: no automation call changes them.
 */
UCLASS(config=Game, defaultconfig, meta = (DisplayName = "EngineWire Remote Access"))
class ENGINEWIRE_API UEngineWireRemoteAccessSettings : public UDeveloperSettings
{
    GENERATED_BODY()

public:
    /** Let cloud AI apps reach this editor through a tunnel. EngineWire then also listens on the Remote Access Port, on
     *  this machine only; point the tunnel there, never at the Native MCP Port. Everything that arrives on that port is
     *  treated as coming from the internet: it signs in with OAuth (you approve each app) or sends a scoped token, and
     *  the all-powerful capability token never works there. Turning it off also ends every connect link not used yet.
     *  Off by default. The editor's ENGINEWIRE_REMOTE_URL environment variable, set to a URL, allows remote clients for
     *  that run only, with that Public URL, and leaves this setting as it is (Allow Remote Clients For This Run).
     *  Setting this, here or in Tools > Connect AI Apps, takes over from the variable for the rest of the run.
     *  It is saved in the project's DefaultGame.ini, which source control shares, but it lets apps in only on a machine
     *  where it was switched on in this editor (recorded in Saved/MCP): a teammate's checkout stays closed until they
     *  switch it on in Tools > Connect AI Apps themselves. */
    UPROPERTY(config, EditAnywhere, Category = "Remote Access", meta = (DisplayName = "Allow Remote Clients"))
    bool bAllowRemoteClients = false;

    /** On when the editor started with ENGINEWIRE_REMOTE_URL set to a URL: remote clients are allowed for this run only.
     *  It is never saved, so the next start without the variable has remote access as Allow Remote Clients says.
     *  Unticking it ends only this run's allowance: remote access stays on while Allow Remote Clients is on too, so
     *  switch that off (here or in Tools > Connect AI Apps) to turn remote access off. */
    UPROPERTY(Transient, EditAnywhere, Category = "Remote Access",
        meta = (DisplayName = "Allow Remote Clients For This Run", EditCondition = "bAllowRemoteClientsThisRun", EditConditionHides))
    bool bAllowRemoteClientsThisRun = false;

    /** Give this editor a public https address with EngineWire's built-in tunnel client, with nothing to install or
     *  host: it uses the free OpenTunnel service (Tunnel Server) and keeps its key and certificate in Saved/MCP/tunnel.
     *  The visitor's encryption ends in this editor, so the tunnel service sees only ciphertext, and the address is a
     *  long random name that no certificate log lists. Used only while Public URL is empty. */
    UPROPERTY(config, EditAnywhere, Category = "Remote Access",
        meta = (DisplayName = "Use Built-In Tunnel", EditCondition = "bAllowRemoteClients || bAllowRemoteClientsThisRun"))
    bool bUseBuiltInTunnel = true;

    /** The OpenTunnel server the built-in tunnel uses: the free hosted one, or one you run yourself, at an https address
     *  (also on this machine: the tunnel reaches its server only over TLS). A new server gives a new address, and
     *  connected apps sign in again. */
    UPROPERTY(config, EditAnywhere, Category = "Remote Access",
        meta = (DisplayName = "Tunnel Server", EditCondition = "(bAllowRemoteClients || bAllowRemoteClientsThisRun) && bUseBuiltInTunnel"))
    FString TunnelServer = TEXT("https://opentunnel.xyz");

    /** Your own tunnel's https address, with no path, e.g. https://unreal.example.com (Cloudflare Tunnel, ngrok, the
     *  OpenTunnel CLI); leave it empty to use the built-in tunnel. Apps connect to <Public URL>/mcp. A request that names
     *  another host is refused, and every sign-in is bound to this address: when it changes, connected apps sign in
     *  again. */
    UPROPERTY(config, EditAnywhere, Category = "Remote Access",
        meta = (DisplayName = "Public URL", EditCondition = "bAllowRemoteClients || bAllowRemoteClientsThisRun"))
    FString PublicUrl;

    /** The port the tunnel forwards to, on 127.0.0.1. Must differ from the WebSocket ports and from native MCP's port:
     *  the Native MCP Port, or MCP_NATIVE_PORT where the editor's environment sets it. */
    UPROPERTY(config, EditAnywhere, Category = "Remote Access",
        meta = (DisplayName = "Remote Access Port", EditCondition = "bAllowRemoteClients || bAllowRemoteClientsThisRun",
            ClampMin = "1", ClampMax = "65535"))
    int32 RemoteAccessPort = 3001;

    /** Apps sign in with OAuth 2.1: each one opens an EngineWire page where you approve it, in the editor or with a
     *  capability token, and choose its scopes and folders. ChatGPT needs this. */
    UPROPERTY(config, EditAnywhere, Category = "Remote Access",
        meta = (DisplayName = "Allow OAuth Sign-In", EditCondition = "bAllowRemoteClients || bAllowRemoteClientsThisRun"))
    bool bAllowOAuth = true;

    /** Apps may register themselves before signing in (OAuth Dynamic Client Registration, claude.ai's "automatic
     *  registration"). Such an app names itself, so the sign-in page says its name is not verified. Apps that publish a
     *  client metadata document (ChatGPT, Claude) do not need this. Turned off, an app that registered itself can neither
     *  sign in nor renew its sign-in, so it stops within Access Token Minutes; Tools > Connect AI Apps signs it out at once. */
    UPROPERTY(config, EditAnywhere, Category = "Remote Access",
        meta = (DisplayName = "Allow Self-Registered Apps", EditCondition = "(bAllowRemoteClients || bAllowRemoteClientsThisRun) && bAllowOAuth"))
    bool bAllowDynamicRegistration = true;

    /** A scoped capability token also works remotely, sent as Authorization: Bearer <token> (claude.ai's API key option,
     *  API agents). Its scopes, folders and quotas apply as they do locally. */
    UPROPERTY(config, EditAnywhere, Category = "Remote Access",
        meta = (DisplayName = "Accept Scoped Tokens", EditCondition = "bAllowRemoteClients || bAllowRemoteClientsThisRun"))
    bool bAllowScopedTokens = true;

    /** Minutes an OAuth access token lasts; an app renews it with its refresh token without asking you again. */
    UPROPERTY(config, EditAnywhere, Category = "Remote Access",
        meta = (DisplayName = "Access Token Minutes", EditCondition = "(bAllowRemoteClients || bAllowRemoteClientsThisRun) && bAllowOAuth",
            ClampMin = "5", ClampMax = "1440"))
    int32 AccessTokenMinutes = 60;

    /** Days an approved app stays signed in without being used. Each use starts the count again. */
    UPROPERTY(config, EditAnywhere, Category = "Remote Access",
        meta = (DisplayName = "Sign-In Days", EditCondition = "(bAllowRemoteClients || bAllowRemoteClientsThisRun) && bAllowOAuth",
            ClampMin = "1", ClampMax = "365"))
    int32 SignInDays = 30;

    /** Whether remote clients may reach this editor now: allowed in the settings and switched on on this machine, or for
     *  this run by ENGINEWIRE_REMOTE_URL. */
    bool AllowsRemoteClients() const;

    virtual FName GetCategoryName() const override { return FName(TEXT("Plugins")); }
    virtual FText GetSectionText() const override;
    virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
};
