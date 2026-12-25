#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "McpCapabilityScopes.h"
#include "EngineWireSettings.generated.h"

/** Let AI apps work in this editor, and choose what they may do. */
UCLASS(config=Game, defaultconfig, meta = (DisplayName = "EngineWire"))
class ENGINEWIRE_API UEngineWireSettings : public UDeveloperSettings
{
    GENERATED_BODY()

public:
    UEngineWireSettings();

    /** If true, the plugin starts its WebSocket listener (Listen Ports) when the editor starts, for clients of that
     *  protocol (bridge_hello, then automation_request), such as another plugin's client of actions it registered with
     *  RegisterHandler. Off by default: MCP clients and the stdio proxy use the native MCP server at /mcp, which does
     *  not need it. Takes effect when the editor starts. */
    UPROPERTY(config, EditAnywhere, Category = "WebSocket", meta = (ConfigRestartRequired = true))
    bool bAlwaysListen;

    /** Host to bind the listening sockets. Default: 127.0.0.1 (loopback). Native MCP only ever binds loopback: a LAN
     * host makes it fall back to 127.0.0.1, or not start when Allow Non Loopback is on. The WebSocket listener binds a
     * LAN address only with Allow Non Loopback, Require Capability Token and Enable Tls.
     */
    UPROPERTY(config, EditAnywhere, Category = "WebSocket", meta = (ConfigRestartRequired = true))
    FString ListenHost;

    /** Comma-separated list of ports to listen on. Example: "8090,8091" */
    UPROPERTY(config, EditAnywhere, Category = "WebSocket", meta = (ConfigRestartRequired = true))
    FString ListenPorts;

    /** When true, require a capability token for incoming connections (enforces matching token). */
    UPROPERTY(config, EditAnywhere, Category = "Safety")
    bool bRequireCapabilityToken;

    // The capability token clients must send (the X-MCP-Capability-Token header on native MCP, bridge_hello on the
    // WebSocket). Empty by default: the plugin then makes one for this project in Saved/MCP/capability-token, which the
    // stdio proxy reads. A token set here is used instead of that file, and the proxy does not see it: give the proxy
    // the same value as MCP_AUTOMATION_CAPABILITY_TOKEN. It carries every scope, Admin included.
    UPROPERTY(config, EditAnywhere, Category = "Safety")
    FString CapabilityToken;

    /** Scoped capability tokens. Each narrows authority and never widens it: its own
     * scopes (Read/Write/Destructive, never Admin), content path prefixes, projects
     * and per-minute quotas. The CapabilityToken above carries Admin. These settings
     * are the only place a scoped token is stored. */
    UPROPERTY(config, EditAnywhere, Category = "Safety")
    TArray<FMcpScopedCapabilityToken> ScopedCapabilityTokens;

    /** Seconds the WebSocket bridge waits, after a listener error or its last connection closing, before it opens
     *  any of its listeners that is down. 0 or less keeps 5. */
    UPROPERTY(config, EditAnywhere, Category = "WebSocket", meta = (ConfigRestartRequired = true, ClampMin = "0.0"))
    float AutoReconnectDelay;

    /** SECURITY WARNING: When enabled, allows the WebSocket transport to bind to
     * non-loopback addresses (it also needs Require Capability Token and Enable Tls).
     * This exposes editor automation to the local network. Native MCP never binds
     * off-loopback: it has no TLS, so reach it through an SSH tunnel. Default: false.
     */
    UPROPERTY(config, EditAnywhere, Category = "WebSocket", meta = (ConfigRestartRequired = true))
    bool bAllowNonLoopback;

    /** Maximum output width or height accepted by Movie Render Queue. */
    UPROPERTY(config, EditAnywhere, Category = "Renders and Recordings",
        meta = (ClampMin = "1", ClampMax = "16384"))
    int32 MaxMovieRenderResolutionDimension;

    /** Maximum width multiplied by height accepted by Movie Render Queue. */
    UPROPERTY(config, EditAnywhere, Category = "Renders and Recordings",
        meta = (ClampMin = "1"))
    int64 MaxMovieRenderPixelCount;

    /** Maximum effective output frames accepted per MRQ job, including handles. */
    UPROPERTY(config, EditAnywhere, Category = "Renders and Recordings",
        meta = (ClampMin = "1"))
    int32 MaxMovieRenderFrameCount;

    /** Maximum effective output frame rate accepted by Movie Render Queue. */
    UPROPERTY(config, EditAnywhere, Category = "Renders and Recordings",
        meta = (ClampMin = "1", ClampMax = "240"))
    int32 MaxMovieRenderEffectiveFrameRate = 240;

    /** Maximum handle frames accepted on either side of an MRQ shot. */
    UPROPERTY(config, EditAnywhere, Category = "Renders and Recordings",
        meta = (ClampMin = "0"))
    int32 MaxMovieRenderHandleFrameCount;

    /** Maximum spatial or temporal anti-aliasing sample count. */
    UPROPERTY(config, EditAnywhere, Category = "Renders and Recordings",
        meta = (ClampMin = "1"))
    int32 MaxMovieRenderSampleCount;

    /** Maximum spatial x temporal anti-aliasing sample product. */
    UPROPERTY(config, EditAnywhere, Category = "Renders and Recordings",
        meta = (ClampMin = "1"))
    int32 MaxMovieRenderCombinedSampleCount;

    /** Maximum console variables accepted in one MRQ configuration request. */
    UPROPERTY(config, EditAnywhere, Category = "Renders and Recordings",
        meta = (ClampMin = "0"))
    int32 MaxMovieRenderConsoleVariables;

    /** Exact MRQ console-variable names that automation may set. */
    UPROPERTY(config, EditAnywhere, Category = "Renders and Recordings")
    TArray<FString> MovieRenderConsoleVariableAllowlist;

    /** Maximum absolute value accepted for an allowlisted MRQ console variable. */
    UPROPERTY(config, EditAnywhere, Category = "Renders and Recordings",
        meta = (ClampMin = "0.0"))
    float MaxMovieRenderConsoleVariableMagnitude;

    /** Executor classes that callers may select explicitly. */
    UPROPERTY(config, EditAnywhere, Category = "Renders and Recordings")
    TArray<FString> MovieRenderExecutorClassAllowlist;

    /** Burn-in widget classes that callers may select explicitly. */
    UPROPERTY(config, EditAnywhere, Category = "Renders and Recordings")
    TArray<FString> MovieRenderBurnInClassAllowlist;

    // Maximum enabled jobs the Movie Render Queue may hold when a render is checked.
    UPROPERTY(config, EditAnywhere, Category = "Renders and Recordings",
        meta = (ClampMin = "1"))
    int32 MaxMovieRenderEnabledJobs;

    /** Maximum total jobs retained in the Movie Render Queue. */
    UPROPERTY(config, EditAnywhere, Category = "Renders and Recordings",
        meta = (ClampMin = "1"))
    int32 MaxMovieRenderQueueJobs;

    // Maximum render work over the queue's enabled jobs, each counted as pixels x frames x anti-aliasing samples.
    UPROPERTY(config, EditAnywhere, Category = "Renders and Recordings",
        meta = (ClampMin = "1"))
    int64 MaxMovieRenderAggregateWork;

    /** Maximum frame-number zero padding accepted in output settings. */
    UPROPERTY(config, EditAnywhere, Category = "Renders and Recordings",
        meta = (ClampMin = "1"))
    int32 MaxMovieRenderZeroPadFrameNumbers;

    // Maximum folder entries read when a render's output folder is scanned for the files it wrote.
    UPROPERTY(config, EditAnywhere, Category = "Renders and Recordings",
        meta = (ClampMin = "1"))
    int32 MaxMovieRenderOutputScanFiles;

    /** Maximum server-side MRQ wait deadline in milliseconds. */
    UPROPERTY(config, EditAnywhere, Category = "Renders and Recordings",
        meta = (ClampMin = "1"))
    int32 MaxMovieRenderTimeoutMs;

    /** Maximum time to wait for a timed-out executor to settle after cancellation. */
    UPROPERTY(config, EditAnywhere, Category = "Renders and Recordings",
        meta = (ClampMin = "1", ClampMax = "30000"))
    int32 MaxMovieRenderCancellationWaitMs;

    // Exact Take Recorder source class paths a recording request may add; any other class is refused.
    UPROPERTY(config, EditAnywhere, Category = "Renders and Recordings")
    TArray<FString> TakeRecorderSourceClassAllowlist;

    /** Maximum number of actor or class entries accepted by one Take Recorder request. */
    UPROPERTY(config, EditAnywhere, Category = "Renders and Recordings",
        meta = (ClampMin = "1"))
    int32 MaxTakeRecorderSourceItems;

    /** Maximum length accepted for Take Recorder actor names and class paths. */
    UPROPERTY(config, EditAnywhere, Category = "Renders and Recordings",
        meta = (ClampMin = "1"))
    int32 MaxTakeRecorderStringLength;

    /** Enable TLS for the automation bridge WebSocket server. */
    UPROPERTY(config, EditAnywhere, Category = "WebSocket", meta = (ConfigRestartRequired = true))
    bool bEnableTls;

    /** PEM certificate path used for TLS (server). */
    UPROPERTY(config, EditAnywhere, Category = "WebSocket", meta = (ConfigRestartRequired = true))
    FString TlsCertificatePath;

    /** PEM private key path used for TLS (server). */
    UPROPERTY(config, EditAnywhere, Category = "WebSocket", meta = (ConfigRestartRequired = true))
    FString TlsPrivateKeyPath;

    /** Max inbound WebSocket messages per minute before disconnect (0 = disabled). */
    UPROPERTY(config, EditAnywhere, Category = "WebSocket", meta = (ConfigRestartRequired = true, ClampMin = "0"))
    int32 MaxMessagesPerMinute;

    /** Max inbound automation_request messages per minute before disconnect (0 = disabled). */
    UPROPERTY(config, EditAnywhere, Category = "WebSocket", meta = (ConfigRestartRequired = true, ClampMin = "0"))
    int32 MaxAutomationRequestsPerMinute;

    /** When true, the plugin will open multiple listen sockets provided by ListenPorts. */
    UPROPERTY(config, EditAnywhere, Category = "WebSocket", meta = (ConfigRestartRequired = true))
    bool bMultiListen;

    // Heartbeat settings
    /** How many seconds without a heartbeat before a connection is considered timed out. If <= 0, heartbeat timeout checking is disabled. */
    UPROPERTY(config, EditAnywhere, Category = "WebSocket", meta = (ConfigRestartRequired = true, ClampMin = "0.0"))
    float HeartbeatTimeoutSeconds;

    // Server socket tuning
    /** Backlog parameter passed to listen() when creating the listening socket. If <= 0, engine default will be used. */
    UPROPERTY(config, EditAnywhere, Category = "WebSocket", meta = (ConfigRestartRequired = true))
    int32 ListenBacklog;

    /** How long (seconds) the server socket thread should sleep when no incoming connection; small values reduce CPU but increase latency. If <= 0, engine default will be used. */
    UPROPERTY(config, EditAnywhere, Category = "WebSocket", meta = (ConfigRestartRequired = true, ClampMin = "0.0"))
    float AcceptSleepSeconds;

    /** Seconds between ticks of the WebSocket bridge's connection manager (heartbeat expiry, the listener re-open
     *  countdown, content-root and change pushes). 0 or less uses 0.25. */
    UPROPERTY(config, EditAnywhere, Category = "WebSocket", meta = (ConfigRestartRequired = true, ClampMin = "0.0"))
    float TickerIntervalSeconds;

    /** Lets the client's consent form offer, beside "allow this call", "allow this capability under this call's folder
     *  for the next few calls or minutes". Only you can open one, by that answer; never for elevated consent or Admin
     *  scope; an editor restart closes every one, and unreal configure lists and revokes them. Off by default. */
    UPROPERTY(config, EditAnywhere, Category = "Safety", meta = (DisplayName = "Allow Consent Windows"))
    bool bAllowConsentWindows = false;

    /** Calls one window covers at most. */
    UPROPERTY(config, EditAnywhere, Category = "Safety", meta = (ClampMin = "1", ClampMax = "50"))
    int32 ConsentWindowMaxCalls = 20;

    /** Minutes one window lasts at most. */
    UPROPERTY(config, EditAnywhere, Category = "Safety", meta = (ClampMin = "1", ClampMax = "30"))
    int32 ConsentWindowMinutes = 10;

    /** A window opens only after you press Allow on a notification in the editor as well, so a client that answers its
     *  own consent forms cannot open one alone. */
    UPROPERTY(config, EditAnywhere, Category = "Safety", meta = (DisplayName = "Confirm Consent Windows In Editor"))
    bool bConfirmConsentWindowsInEditor = true;

    /** Plugins whose EngineWire extension providers may add capabilities, by plugin name. Empty by default: a provider
     *  that is not listed is shown by manage_tools list_extensions but adds nothing. Read when the editor starts. */
    UPROPERTY(config, EditAnywhere, Category = "Safety", meta = (ConfigRestartRequired = true))
    TArray<FString> TrustedExtensionProviders;

    // ── Native MCP Streamable HTTP ──────────────────────────────────────

    /** Enable native MCP Streamable HTTP endpoint (POST /mcp), on by default.
     * AI clients (Claude Code, Cursor, etc.) connect directly, or through the npm package's stdio proxy.
     * Requires editor restart after changing. */
    UPROPERTY(config, EditAnywhere, Category = "Local Server",
        meta = (ConfigRestartRequired = true, DisplayName = "Enable Native MCP Server"))
    bool bEnableNativeMCP = true;

    /** Port for the native MCP HTTP server. Must differ from WebSocket ports. 0 gives this project a port of its own
     *  (49152-65535, from its path; the next free one when taken), which the stdio proxy finds in Saved/MCP/endpoint.json. */
    UPROPERTY(config, EditAnywhere, Category = "Local Server",
        meta = (ConfigRestartRequired = true, DisplayName = "Native MCP Port", EditCondition = "bEnableNativeMCP",
                ClampMin = "0", ClampMax = "65535"))
    int32 NativeMCPPort = 3000;

    /** Enable every tool category at startup; off enables only the core category until manage_tools enables more. */
    UPROPERTY(config, EditAnywhere, Category = "Local Server",
        meta = (ConfigRestartRequired = true, DisplayName = "Load All Tools on Start", EditCondition = "bEnableNativeMCP"))
    bool bLoadAllToolsOnStart = true;

    /** Maximum per-session MCP requests per minute (HTTP/SSE only). Counts
     *  every request method, not just tool calls. 0 disables the cap. */
    UPROPERTY(config, EditAnywhere, Category = "Local Server",
        meta = (ClampMin = "0"))
    int32 MaxClientRequestsPerMinute = 600;

    /** Maximum per-session MCP tool calls per minute (HTTP/SSE only). 0
     *  disables the cap. */
    UPROPERTY(config, EditAnywhere, Category = "Local Server",
        meta = (ClampMin = "0"))
    int32 MaxClientToolCallsPerMinute = 120;

    /** What every AI app should know about your project: conventions, folders, what to leave alone. Each app reads it as it
     *  connects (MCP's server instructions), after the default text's list of areas and before its rules. Keep it short:
     *  some apps cut the whole text at about 2,000 characters, and what they cut is the end. */
    UPROPERTY(config, EditAnywhere, Category = "Notes for your AI",
        meta = (ConfigRestartRequired = true, DisplayName = "Notes for your AI", MultiLine = "true"))
    FString NativeMCPInstructions;

    // ── Epic's Unreal MCP ───────────────────────────────────────────────

    /** Work with Epic's own Unreal MCP (the ModelContextProtocol and Toolset Registry plugins, Experimental from UE 5.8):
     *  list and call Epic's editor toolsets through EngineWire (list_editor_toolsets, call_editor_tool), and register
     *  the EngineWire toolset in Epic's Toolset Registry so Epic's server reaches EngineWire. Off by default: EngineWire's
     *  catalog then has none of Epic's tools and Epic's server has none of EngineWire's, whatever plugins are on. Takes
     *  effect at once, no restart. The editor's ENGINEWIRE_EPIC_MCP environment variable (1 or 0) overrides it. */
    UPROPERTY(config, EditAnywhere, Category = "Epic MCP", meta = (DisplayName = "Use Epic's Unreal MCP"))
    bool bEnableEpicMcp = false;

    /** The Scoped Tokens profile whose token and scopes the EngineWire toolset runs under. Where Epic's Unreal MCP plugin
     *  (and its Toolset Registry) is on, EngineWire registers a toolset named EngineWire there, so a client of Epic's
     *  server reaches EngineWire's search, describe and execute through it; each call comes back into this plugin's
     *  /mcp with that profile's token, so its scopes, path and project limits and consent apply as for any client.
     *  Empty, or a profile with no token, registers no toolset; so does Use Epic's Unreal MCP off. */
    UPROPERTY(config, EditAnywhere, Category = "Epic MCP", meta = (DisplayName = "EngineWire Toolset Profile", EditCondition = "bEnableEpicMcp"))
    FString EpicMcpToolsetProfile;

private:
    static volatile int32& EditGenerationCounter()
    {
        static volatile int32 Counter = 0;
        return Counter;
    }

public:
    virtual FName GetCategoryName() const override { return FName(TEXT("Plugins")); }
    virtual FText GetSectionText() const override;

    // Where the settings lived before the plugin was renamed EngineWire. A project with
    // nothing under the current section still reads this one (see PostInitProperties).
    static constexpr const TCHAR* LegacyConfigSection = TEXT("/Script/McpAutomationBridge.McpAutomationBridgeSettings");
    virtual void PostInitProperties() override;

    // Bumped on every settings edit so caches derived from these values (the
    // capability-principal candidate table) rebuild without re-reading settings
    // on every request. Never derived from, and never reveals, a token.
    static int32 GetEditGeneration()
    {
        return FPlatformAtomics::AtomicRead(&EditGenerationCounter());
    }

    // These settings are the automation channel's security posture and hold its tokens:
    // no automation read or write may reach them. The resolved class is checked as well as
    // the text, since a short-name lookup finds this class under any casing or module path.
    // The old section name is covered too: its values still load when the new one is empty.
    static bool IsAutomationTarget(const FString& SectionOrCategory, const UClass* Resolved)
    {
        return SectionOrCategory.Contains(TEXT("EngineWire"), ESearchCase::IgnoreCase) ||
               SectionOrCategory.Contains(TEXT("McpAutomationBridge"), ESearchCase::IgnoreCase) ||
               (Resolved && Resolved->IsChildOf(StaticClass()));
    }

    // Persist changed properties immediately when edited in Project Settings
    virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override
    {
        Super::PostEditChangeProperty(PropertyChangedEvent);
        FPlatformAtomics::InterlockedIncrement(&EditGenerationCounter());
        SaveConfig();
    }
};
