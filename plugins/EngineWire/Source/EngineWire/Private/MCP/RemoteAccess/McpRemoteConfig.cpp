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

bool IsHostChar(TCHAR Ch)
{
	return FChar::IsAlnum(Ch) || Ch == TEXT('.') || Ch == TEXT('-');
}

// The host part of a Host header or authority: "[::1]:3000" -> "[::1]", "a.b:443" -> "a.b".
FString RemoteHostOnly(const FString& Authority, FString* OutPort = nullptr)
{
	FString Host = Authority;
	FString Port;
	if (Host.StartsWith(TEXT("[")))
	{
		int32 End = INDEX_NONE;
		if (Host.FindChar(TEXT(']'), End))
		{
			Port = Host.Mid(End + 1);
			Host = Host.Left(End + 1);
			Port.RemoveFromStart(TEXT(":"));
		}
	}
	else
	{
		Authority.Split(TEXT(":"), &Host, &Port);
		if (Host.IsEmpty())
		{
			Host = Authority;
		}
	}
	if (OutPort)
	{
		*OutPort = Port;
	}
	return Host.ToLower();
}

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
	FString ServerAuthority;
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
	else if (bTunnelWanted && !McpRemoteConfig::ParsePublicUrl(Settings->TunnelServer.TrimStartAndEnd(), Config.TunnelApi, ServerAuthority, Error))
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

bool ParsePublicUrl(const FString& In, FString& OutOrigin, FString& OutAuthority, FString& OutError)
{
	FString Scheme;
	FString Rest;
	if (!In.Split(TEXT("://"), &Scheme, &Rest))
	{
		OutError = TEXT("it must start with https://");
		return false;
	}
	Scheme = Scheme.ToLower();
	Rest.RemoveFromEnd(TEXT("/"));
	if (Rest.IsEmpty() || Rest.Contains(TEXT("/")) || Rest.Contains(TEXT("?")) || Rest.Contains(TEXT("#"))
		|| Rest.Contains(TEXT("@")))
	{
		OutError = TEXT("give the address alone, with no path, query or user name");
		return false;
	}
	FString Port;
	const FString Host = RemoteHostOnly(Rest, &Port);
	if (Host.IsEmpty() || Host.StartsWith(TEXT("[")) || Host.StartsWith(TEXT(".")) || Host.StartsWith(TEXT("-")))
	{
		OutError = TEXT("the host name is missing or not a DNS name");
		return false;
	}
	for (const TCHAR Ch : Host)
	{
		if (!IsHostChar(Ch))
		{
			OutError = TEXT("the host name may hold only letters, digits, dots and hyphens");
			return false;
		}
	}
	int32 PortNumber = 0;
	if (!Port.IsEmpty() && (!LexTryParseString(PortNumber, *Port) || PortNumber < 1 || PortNumber > 65535))
	{
		OutError = TEXT("the port is not a number from 1 to 65535");
		return false;
	}
	// OAuth 2.1 requires https for every endpoint but a loopback one, which never leaves this machine.
	if (Scheme != TEXT("https") && !(Scheme == TEXT("http") && IsLoopbackHost(Host)))
	{
		OutError = TEXT("it must be https (http only for localhost)");
		return false;
	}
	const bool bDefaultPort = Port.IsEmpty() || (Scheme == TEXT("https") ? PortNumber == 443 : PortNumber == 80);
	OutAuthority = bDefaultPort ? Host : FString::Printf(TEXT("%s:%d"), *Host, PortNumber);
	OutOrigin = Scheme + TEXT("://") + OutAuthority;
	return true;
}

bool HostMatches(const FString& HostHeader, const FMcpRemoteConfig& Config)
{
	if (!Config.bEnabled)
	{
		return false;
	}
	FString Port;
	const FString Host = RemoteHostOnly(HostHeader.TrimStartAndEnd(), &Port);
	const FString Default = Config.Origin.StartsWith(TEXT("https:")) ? TEXT("443") : TEXT("80");
	const FString Named = Port.IsEmpty() || Port == Default ? Host : Host + TEXT(":") + Port;
	return Named.Equals(Config.Authority, ESearchCase::CaseSensitive);
}

bool IsLoopbackHost(const FString& HostHeader)
{
	const FString Host = RemoteHostOnly(HostHeader.TrimStartAndEnd());
	bool bDotted = Host.StartsWith(TEXT("127.")) && Host.Len() <= 15;
	for (const TCHAR Ch : Host)
	{
		bDotted = bDotted && (FChar::IsDigit(Ch) || Ch == TEXT('.'));
	}
	return Host.IsEmpty() || Host == TEXT("localhost") || Host == TEXT("[::1]") || Host == TEXT("::1") || bDotted;
}

bool IsMcpPath(const FString& Path)
{
	if (Path.Equals(TEXT("/mcp"), ESearchCase::CaseSensitive))
	{
		return true;
	}
	const FString Code = Path.StartsWith(TEXT("/connect/")) ? Path.Mid(9) : FString();
	bool bCode = Code.Len() >= 16 && Code.Len() <= 64;
	for (const TCHAR Ch : Code)
	{
		bCode &= (FChar::IsAlnum(Ch) && Ch < 128) || Ch == TEXT('-') || Ch == TEXT('_');
	}
	return bCode;
}
}
