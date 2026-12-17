#include "MCP/RemoteAccess/McpRemoteConfig.h"

#include "Core/Subsystem/McpEndpointFile.h"
#include "Core/Subsystem/McpNativePort.h"
#include "EngineWireRemoteAccessSettings.h"
#include "EngineWireSettings.h"
#include "HAL/PlatformMisc.h"
#include "MCP/RemoteAccess/OAuth/McpRemoteStore.h"
#include "Misc/ScopeLock.h"

#include <atomic>

namespace
{
std::atomic<int32> GEdits{0};
std::atomic<int32> GOrigins{0};
FCriticalSection GTunnelMutex;
FString GTunnelOrigin;

// Everything the configuration is built from that can change while the editor runs. The environment changes only by a
// restart in practice, but reading it is cheap and keeps the rule simple.
struct FRemoteConfigKey
{
	int32 Edits = -1;            // remote access settings edits
	int32 MainEdits = -1;        // EngineWire settings edits (Enable Native MCP, Native MCP Port)
	int32 Origins = -1;          // tunnel addresses given
	int32 NativeAsked = -1;      // MCP_NATIVE_PORT, else Native MCP Port
	int32 NativeListening = -1;  // where native MCP listens now
	FString Env;                 // ENGINEWIRE_REMOTE_URL

	static FRemoteConfigKey Now(const UEngineWireSettings* Main)
	{
		FRemoteConfigKey Key;
		Key.Edits = GEdits.load();
		Key.MainEdits = UEngineWireSettings::GetEditGeneration();
		Key.Origins = GOrigins.load();
		Key.NativeAsked = Main ? McpNativePort::Requested(*Main) : 0;
		Key.NativeListening = McpNativePort::Listening();
		Key.Env = FPlatformMisc::GetEnvironmentVariable(TEXT("ENGINEWIRE_REMOTE_URL"));
		return Key;
	}

	bool operator==(const FRemoteConfigKey& Other) const
	{
		return Edits == Other.Edits && MainEdits == Other.MainEdits && Origins == Other.Origins
			&& NativeAsked == Other.NativeAsked && NativeListening == Other.NativeListening && Env.Equals(Other.Env, ESearchCase::CaseSensitive);
	}
};

// The remote door needs a port native MCP does not use: the one it listens on now, and the one it starts on (0 asks for
// this project's own port).
bool IsNativePort(int32 Port, const FRemoteConfigKey& Key)
{
	return Port == Key.NativeListening || Port == (Key.NativeAsked == 0 ? McpEndpointFile::ProjectPort() : Key.NativeAsked);
}

FMcpRemoteConfig BuildRemoteConfig(const FRemoteConfigKey& Key)
{
	FMcpRemoteConfig Config;
	const UEngineWireRemoteAccessSettings* Settings = GetDefault<UEngineWireRemoteAccessSettings>();
	const UEngineWireSettings* Main = GetDefault<UEngineWireSettings>();
	if (!Settings || !Main)
	{
		return Config;
	}
	const FString EnvUrl = Key.Env.TrimStartAndEnd();
	const FString OwnUrl = EnvUrl.IsEmpty() ? Settings->PublicUrl.TrimStartAndEnd() : EnvUrl;
	const bool bTunnelWanted = OwnUrl.IsEmpty() && Settings->bUseBuiltInTunnel;
	FString Url = OwnUrl;
	if (bTunnelWanted)
	{
		FScopeLock Lock(&GTunnelMutex);
		Url = GTunnelOrigin;
	}
	const bool bAsked = Settings->AllowsRemoteClients();
	Config.bAsked = bAsked;
	Config.Port = Settings->RemoteAccessPort;
	Config.bOAuth = Settings->bAllowOAuth;
	Config.bDynamicRegistration = Settings->bAllowOAuth && Settings->bAllowDynamicRegistration;
	Config.bScopedTokens = Settings->bAllowScopedTokens;
	Config.AccessTokenSeconds = FMath::Clamp(Settings->AccessTokenMinutes, 5, 1440) * 60;
	Config.SignInSeconds = static_cast<int64>(FMath::Clamp(Settings->SignInDays, 1, 365)) * 86400;
	Config.Edits = static_cast<int64>(Key.Edits) + Key.MainEdits;
	if (!bAsked)
	{
		return Config;
	}
	FString Error;
	if (Config.Port < 1 || Config.Port > 65535 || IsNativePort(Config.Port, Key))
	{
		Config.Problem = TEXT("Remote Access Port must be a port of its own (1-65535), not native MCP's (Native MCP Port, or ")
			TEXT("MCP_NATIVE_PORT where the editor's environment sets it).");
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
	static FRemoteConfigKey CachedKey;
	const FRemoteConfigKey Key = FRemoteConfigKey::Now(GetDefault<UEngineWireSettings>());
	FScopeLock Lock(&CacheMutex);
	if (!(CachedKey == Key))
	{
		Cached = BuildRemoteConfig(Key);
		CachedKey = Key;
	}
	return Cached;
}

void NoteSettingsEdited()
{
	// Off, no link can be made; one made before must not sign anyone in when it is switched on again, whether or not
	// the door ever listened (a port another program holds keeps it closed while links can still be made).
	const UEngineWireRemoteAccessSettings* Settings = GetDefault<UEngineWireRemoteAccessSettings>();
	if (Settings && !Settings->AllowsRemoteClients())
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
	// Held apart from Allow Remote Clients, which every settings save writes out: this run only.
	GetMutableDefault<UEngineWireRemoteAccessSettings>()->bAllowRemoteClientsThisRun = true;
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
	GOrigins.fetch_add(1);
}
}
