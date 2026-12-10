#include "MCP/RemoteAccess/McpRemoteConfig.h"

#include "EngineWireRemoteAccessSettings.h"
#include "EngineWireSettings.h"
#include "HAL/PlatformMisc.h"
#include "MCP/RemoteAccess/OAuth/McpRemoteStore.h"
#include "Misc/ScopeLock.h"

#include <atomic>

namespace
{
std::atomic<int32> GEdits{0};
FCriticalSection GTunnelMutex;
FString GTunnelOrigin;

FMcpRemoteConfig BuildRemoteConfig()
{
	FMcpRemoteConfig Config;
	const UEngineWireRemoteAccessSettings* Settings = GetDefault<UEngineWireRemoteAccessSettings>();
	const UEngineWireSettings* Main = GetDefault<UEngineWireSettings>();
	if (!Settings || !Main)
	{
		return Config;
	}
	const FString EnvUrl = FPlatformMisc::GetEnvironmentVariable(TEXT("ENGINEWIRE_REMOTE_URL")).TrimStartAndEnd();
	const FString OwnUrl = EnvUrl.IsEmpty() ? Settings->PublicUrl.TrimStartAndEnd() : EnvUrl;
	const bool bTunnelWanted = OwnUrl.IsEmpty() && Settings->bUseBuiltInTunnel;
	FString Url = OwnUrl;
	if (bTunnelWanted)
	{
		FScopeLock Lock(&GTunnelMutex);
		Url = GTunnelOrigin;
	}
	const bool bAsked = Settings->bAllowRemoteClients;
	Config.Port = Settings->RemoteAccessPort;
	Config.bOAuth = Settings->bAllowOAuth;
	Config.bDynamicRegistration = Settings->bAllowOAuth && Settings->bAllowDynamicRegistration;
	Config.bScopedTokens = Settings->bAllowScopedTokens;
	Config.AccessTokenSeconds = FMath::Clamp(Settings->AccessTokenMinutes, 5, 1440) * 60;
	Config.SignInSeconds = static_cast<int64>(FMath::Clamp(Settings->SignInDays, 1, 365)) * 86400;
	if (!bAsked)
	{
		return Config;
	}
	FString Error;
	if (Config.Port < 1 || Config.Port > 65535 || Config.Port == Main->NativeMCPPort)
	{
		Config.Problem = TEXT("Remote Access Port must be a port of its own (1-65535), not the Native MCP Port.");
	}
	else if (!Main->bEnableNativeMCP)
	{
		Config.Problem = TEXT("Remote access serves the native /mcp endpoint, which is off (Enable Native MCP).");
	}
	else if (!Config.bOAuth && !Config.bScopedTokens)
	{
		Config.Problem = TEXT("Remote access needs OAuth sign-in or scoped tokens; both are off.");
	}
	else if (bTunnelWanted && !McpRemoteConfig::ParseTunnelServer(Settings->TunnelServer.TrimStartAndEnd(), Config.TunnelApi, Error))
	{
		Config.Problem = FString::Printf(TEXT("Tunnel Server '%s' is not usable: %s"), *Settings->TunnelServer, *Error);
	}
	else if (Url.IsEmpty())
	{
		Config.Problem = bTunnelWanted ? TEXT("Waiting for the built-in tunnel's public address.")
			: TEXT("Remote access is on but has no public address: set Public URL, or turn on Use Built-In Tunnel.");
	}
	else if (!McpRemoteConfig::ParsePublicUrl(Url, Config.Origin, Config.Authority, Error))
	{
		Config.Problem = FString::Printf(TEXT("Public URL '%s' is not usable: %s"), *Url, *Error);
	}
	Config.bTunnel = bTunnelWanted && !Config.TunnelApi.IsEmpty();
	Config.bEnabled = Config.Problem.IsEmpty();
	return Config;
}
}

namespace McpRemoteConfig
{
FMcpRemoteConfig Get()
{
	static FCriticalSection CacheMutex;
	static FMcpRemoteConfig Cached;
	static int32 CachedEdits = -1;
	static FString CachedEnv;
	// The environment can change only by a restart in practice, but reading it is cheap and keeps the rule simple.
	const FString Env = FPlatformMisc::GetEnvironmentVariable(TEXT("ENGINEWIRE_REMOTE_URL"));
	const int32 Edits = GEdits.load();
	FScopeLock Lock(&CacheMutex);
	if (CachedEdits != Edits || CachedEnv != Env)
	{
		Cached = BuildRemoteConfig();
		CachedEdits = Edits;
		CachedEnv = Env;
	}
	return Cached;
}

void NoteSettingsEdited()
{
	// Off, no link can be made; one made before must not sign anyone in when it is switched on again, whether or not
	// the door ever listened (a port another program holds keeps it closed while links can still be made).
	const UEngineWireRemoteAccessSettings* Settings = GetDefault<UEngineWireRemoteAccessSettings>();
	if (Settings && !Settings->bAllowRemoteClients)
	{
		McpRemoteStore::ClearLinks();
	}
	GEdits.fetch_add(1);
}

void ApplyEnvironment()
{
	static std::atomic<bool> bApplied{ false };
	if (bApplied.exchange(true) || FPlatformMisc::GetEnvironmentVariable(TEXT("ENGINEWIRE_REMOTE_URL")).TrimStartAndEnd().IsEmpty())
	{
		return;
	}
	GetMutableDefault<UEngineWireRemoteAccessSettings>()->bAllowRemoteClients = true;
	NoteSettingsEdited();
}

void SetTunnelOrigin(const FString& Origin)
{
	{
		FScopeLock Lock(&GTunnelMutex);
		if (GTunnelOrigin == Origin)
		{
			return;
		}
		GTunnelOrigin = Origin;
	}
	GEdits.fetch_add(1);
}
}
