#include "MCP/RemoteAccess/McpRemoteConfig.h"

#include "Core/Subsystem/McpEndpointFile.h"
#include "Core/Subsystem/McpNativePort.h"
#include "EngineWireRemoteAccessSettings.h"
#include "EngineWireSettings.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "MCP/RemoteAccess/McpRemoteAccess.h"
#include "MCP/RemoteAccess/OAuth/McpRemoteStore.h"
#include "MCP/RemoteAccess/Tunnel/McpTunnelIdentity.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"

#include <atomic>

namespace
{
std::atomic<int32> GEdits{0};
std::atomic<int32> GOrigins{0};
FCriticalSection GTunnelMutex;
FString GTunnelOrigin;
// This machine's switch: -1 until its file is read, then 0 off, 1 on, 2 never set here (no file); kept with every change
// made in this editor.
std::atomic<int32> GOnHere{-1};
FCriticalSection GOnHereMutex;
FString GMachineFolder;  // a test's folder in place of Saved/MCP
std::atomic<int32> GSettingsTests{0};  // tests holding the settings changed (FSettingsTestScope)

FString MachineFolderLocked()
{
	return GMachineFolder.IsEmpty() ? FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("MCP")) : GMachineFolder;
}

FString MachineSwitchFileLocked()
{
	return FPaths::Combine(MachineFolderLocked(), TEXT("remote-access-switch.txt"));
}

int32 ReadMachineSwitch()
{
	if (GOnHere.load() < 0)
	{
		FScopeLock Lock(&GOnHereMutex);
		if (GOnHere.load() < 0)
		{
			// A file that cannot be read, or says anything but on, keeps remote access off.
			const FString File = MachineSwitchFileLocked();
			FString Text;
			GOnHere.store(!IFileManager::Get().FileExists(*File) ? 2
				: FFileHelper::LoadFileToString(Text, *File) && Text.StartsWith(TEXT("on\n"), ESearchCase::CaseSensitive) ? 1 : 0);
		}
	}
	return GOnHere.load();
}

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
		Config.Problem = Settings->bAllowRemoteClients ? TEXT("Allow Remote Clients is on in the project's settings, which ")
			TEXT("source control shares, but remote access was not switched on on this machine: switch it on in Tools > ")
			TEXT("Connect AI Apps to let cloud AI apps reach this editor.") : TEXT("");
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
	if (bApplied.exchange(true))
	{
		return;
	}
	if (!FPlatformMisc::GetEnvironmentVariable(TEXT("ENGINEWIRE_REMOTE_URL")).TrimStartAndEnd().IsEmpty())
	{
		// Held apart from Allow Remote Clients, which every settings save writes out: this run only.
		GetMutableDefault<UEngineWireRemoteAccessSettings>()->bAllowRemoteClientsThisRun = true;
		NoteSettingsEdited();
	}
	CarryOverEarlierUse();
}

void CarryOverEarlierUse()
{
	const UEngineWireRemoteAccessSettings* Settings = GetDefault<UEngineWireRemoteAccessSettings>();
	if (!Settings || !Settings->bAllowRemoteClients || ReadMachineSwitch() != 2)
	{
		return;
	}
	const FString Folder = [] { FScopeLock Lock(&GOnHereMutex); return MachineFolderLocked(); }();
	if (McpRemoteStore::ListGrants().Num() > 0 || IFileManager::Get().FileExists(*FPaths::Combine(Folder, TEXT("remote-clients.json")))
		|| McpTunnelStore::HoldsTunnel(FPaths::Combine(Folder, TEXT("tunnel"))))
	{
		const bool bSaved = SetOnForThisMachine(true).IsEmpty();  // it logs a switch it could not save
		UE_CLOG(bSaved, LogMcpRemoteAccess, Log, TEXT("Remote access was used in this editor before (apps signed in or ")
			TEXT("registered, or the built-in tunnel ran), so it counts as switched on on this machine."));
		return;
	}
	UE_CLOG(!Settings->AllowsRemoteClients(), LogMcpRemoteAccess, Display, TEXT("Remote access: Allow Remote Clients is on in ")
		TEXT("the project's settings, which source control shares, but it was not switched on on this machine, so cloud AI ")
		TEXT("apps and scoped tokens from outside are refused here. Switch it on in Tools > Connect AI Apps."));
}

bool IsOnForThisMachine()
{
	return ReadMachineSwitch() == 1;
}

FString SetOnForThisMachine(bool bOn)
{
	FString Problem;
	{
		FScopeLock Lock(&GOnHereMutex);
		const FString File = MachineSwitchFileLocked();
		const FString Text = FString::Printf(TEXT("%s\nRemote access was switched %s in this editor on %s (UTC). Allow Remote ")
			TEXT("Clients in the project's settings, which source control shares, lets cloud AI apps in only on a machine ")
			TEXT("where this file says on. Switch it in Tools > Connect AI Apps.\n"), bOn ? TEXT("on") : TEXT("off"),
			bOn ? TEXT("on") : TEXT("off"), *FDateTime::UtcNow().ToIso8601());
		Problem = FFileHelper::SaveStringToFile(Text, *File) ? FString() : FString::Printf(TEXT("Remote access is %s for this ")
			TEXT("run of the editor only: %s could not be written. Make it writable, then switch remote access %s again."),
			bOn ? TEXT("on") : TEXT("off"), *FPaths::ConvertRelativePathToFull(File), bOn ? TEXT("on") : TEXT("off"));
		UE_CLOG(!Problem.IsEmpty(), LogMcpRemoteAccess, Warning, TEXT("%s"), *Problem);
		GOnHere.store(bOn ? 1 : 0);
	}
	GEdits.fetch_add(1);
	return Problem;
}

bool SettingsUnderTest()
{
	return GSettingsTests.load() > 0;
}

#if WITH_DEV_AUTOMATION_TESTS
FSettingsTestScope::FSettingsTestScope()
{
	GSettingsTests.fetch_add(1);
}

FSettingsTestScope::~FSettingsTestScope()
{
	GSettingsTests.fetch_sub(1);
}

FMachineFolderScope::FMachineFolderScope(const FString& Folder)
{
	FScopeLock Lock(&GOnHereMutex);
	GMachineFolder = Folder;
	GOnHere.store(-1);
	GEdits.fetch_add(1);
}

FMachineFolderScope::~FMachineFolderScope()
{
	FScopeLock Lock(&GOnHereMutex);
	GMachineFolder.Reset();
	GOnHere.store(-1);
	GEdits.fetch_add(1);
}
#endif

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
