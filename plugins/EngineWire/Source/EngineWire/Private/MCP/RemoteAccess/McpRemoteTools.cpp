#include "MCP/RemoteAccess/McpRemoteAccess.h"

#include "Dom/JsonObject.h"
#include "MCP/RemoteAccess/McpRemoteConfig.h"
#include "MCP/RemoteAccess/McpRemoteDoor.h"
#include "MCP/RemoteAccess/OAuth/McpRemoteStore.h"
#include "MCP/RemoteAccess/Tunnel/McpTunnel.h"

// The owner's view of remote access through manage_tools: what get_remote_access, create_connect_link, list_remote_apps
// and revoke_remote_app answer. The records require admin, which only the owner's own token holds.

namespace
{
TSharedPtr<FJsonObject> RemoteToolRefusal(const TCHAR* Code, const FString& Message)
{
	const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetBoolField(TEXT("success"), false);
	Out->SetStringField(TEXT("errorCode"), Code);
	Out->SetStringField(TEXT("error"), Message);
	return Out;
}

TArray<TSharedPtr<FJsonValue>> RemoteToolStrings(const TArray<FString>& Values)
{
	TArray<TSharedPtr<FJsonValue>> Out;
	for (const FString& Value : Values)
	{
		Out.Add(MakeShared<FJsonValueString>(Value));
	}
	return Out;
}

// The remote door as it is, beside the configuration: usable settings can still have nothing listening for them.
TSharedPtr<FJsonObject> ListenerStatus(const FMcpRemoteConfig& Config, FString& OutProblem)
{
	const FMcpRemoteDoorStatus Door = FMcpRemoteDoor::GetStatus();
	const TCHAR* State = Door.Port > 0 ? TEXT("listening") : !Door.Problem.IsEmpty() ? TEXT("failed")
		: !Door.bRunning ? TEXT("stopped") : Config.bEnabled ? TEXT("starting") : TEXT("closed");
	OutProblem = !Door.Problem.IsEmpty() ? Door.Problem : !Door.bRunning && Config.bEnabled
		? FString(TEXT("Native MCP is not serving in this editor, so nothing listens on the Remote Access Port.")) : FString();
	const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetStringField(TEXT("state"), State);
	Out->SetNumberField(TEXT("port"), Door.Port);
	Out->SetStringField(TEXT("problem"), OutProblem);
	return Out;
}

TSharedPtr<FJsonObject> RemoteAccessStatus()
{
	const FMcpRemoteConfig Config = McpRemoteConfig::Get();
	const FMcpTunnelStatus Tunnel = FMcpTunnel::GetStatus();
	const TSharedPtr<FJsonObject> TunnelJson = MakeShared<FJsonObject>();
	TunnelJson->SetStringField(TEXT("state"), Tunnel.State);
	TunnelJson->SetStringField(TEXT("error"), Tunnel.Error);
	TunnelJson->SetNumberField(TEXT("connections"), Tunnel.Connections);
	FString ListenerProblem;
	const TSharedPtr<FJsonObject> Listener = ListenerStatus(Config, ListenerProblem);
	const bool bListening = Listener->GetStringField(TEXT("state")) == TEXT("listening");
	const FString Url = Config.bEnabled ? Config.ResourceUrl() : FString();
	const FString Problem = Config.bEnabled ? ListenerProblem : Config.Problem;
	// With the built-in tunnel an app gets in only while the tunnel is up; until then it says what it does, or its last failure.
	const bool bTunnelUp = Tunnel.State == TEXT("off") || Tunnel.State == TEXT("online");
	const FString TunnelNote = bTunnelUp ? FString()
		: FString::Printf(TEXT(" Tunnel: %s."), Tunnel.Error.IsEmpty() ? *Tunnel.State : *Tunnel.Error);
	const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetBoolField(TEXT("success"), true);
	Out->SetBoolField(TEXT("enabled"), Config.bEnabled);
	Out->SetStringField(TEXT("problem"), Problem);
	Out->SetObjectField(TEXT("listener"), Listener);
	Out->SetStringField(TEXT("mcpUrl"), Url);
	Out->SetObjectField(TEXT("tunnel"), TunnelJson);
	Out->SetNumberField(TEXT("apps"), McpRemoteStore::ListGrants().Num());
	Out->SetNumberField(TEXT("waiting"), McpRemoteStore::ListWaiting().Num());
	Out->SetStringField(TEXT("message"), Config.bEnabled && bListening && bTunnelUp ? FString::Printf(TEXT("Remote access is on at %s."), *Url)
		: Config.bEnabled && !Problem.IsEmpty() ? FString::Printf(TEXT("Remote access is set up for %s but cannot be reached: %s"), *Url, *Problem)
		: Config.bEnabled ? FString::Printf(TEXT("Remote access is connecting at %s.%s"), *Url, *TunnelNote)
		: Problem.IsEmpty() ? FString(TEXT("Remote access is off (Project Settings > Plugins > EngineWire Remote Access)."))
		: TEXT("Remote access is not ready: ") + Problem + TunnelNote);
	return Out;
}

TSharedPtr<FJsonObject> CreateConnectLink(const TSharedPtr<FJsonObject>& Args)
{
	FMcpRemoteChoice Choice;
	const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
	if (Args.IsValid() && Args->TryGetArrayField(TEXT("scopes"), Values))
	{
		for (const TSharedPtr<FJsonValue>& Value : *Values)
		{
			Choice.Scopes.AddUnique(Value.IsValid() ? Value->AsString() : FString());
		}
	}
	Choice.Scopes = Choice.Scopes.Num() > 0 ? Choice.Scopes : TArray<FString>{ TEXT("read"), TEXT("write") };
	if (McpRemoteStore::ScopesOf(Choice.Scopes).Num() != Choice.Scopes.Num())
	{
		return RemoteToolRefusal(TEXT("INVALID_ARGUMENT"), TEXT("scopes may name only read, write and destructive."));
	}
	if (Args.IsValid() && Args->TryGetArrayField(TEXT("folders"), Values))
	{
		for (const TSharedPtr<FJsonValue>& Value : *Values)
		{
			const FString Folder = Value.IsValid() ? Value->AsString() : FString();
			const TArray<FString> Clean = McpRemoteStore::CleanPaths(Folder);
			if (Clean.Num() != 1 || Folder.Contains(TEXT(",")))
			{
				return RemoteToolRefusal(TEXT("INVALID_ARGUMENT"), FString::Printf(
					TEXT("Folder '%s' is not a content folder (/Root/Sub, letters, digits, _ and -)."), *Folder.Left(256)));
			}
			Choice.Paths.AddUnique(Clean[0]);
		}
	}
	double Minutes = 10.0;
	if (Args.IsValid() && Args->TryGetNumberField(TEXT("minutes"), Minutes) && (Minutes < 1.0 || Minutes > 60.0))
	{
		return RemoteToolRefusal(TEXT("INVALID_ARGUMENT"), TEXT("minutes must be from 1 to 60."));
	}
	const FMcpRemoteConfig Config = McpRemoteConfig::Get();
	if (!Config.bEnabled || !Config.bOAuth)
	{
		return RemoteToolRefusal(TEXT("REMOTE_ACCESS_OFF"), Config.bEnabled ? TEXT("OAuth sign-in is off (Allow OAuth Sign-In).")
			: Config.Problem.IsEmpty() ? TEXT("Remote access is off: turn on Allow Remote Clients in Project Settings > Plugins > EngineWire Remote Access.")
			: Config.Problem);
	}
	const int32 Seconds = FMath::RoundToInt(Minutes * 60.0);
	const FString Code = McpRemoteStore::CreateLink(Choice, Seconds);
	if (Code.IsEmpty())
	{
		return RemoteToolRefusal(TEXT("LINK_FAILED"), TEXT("No connect link could be made (no random bytes)."));
	}
	const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetBoolField(TEXT("success"), true);
	Out->SetStringField(TEXT("link"), Config.Origin + TEXT("/connect/") + Code);
	Out->SetNumberField(TEXT("expiresInSeconds"), Seconds);
	Out->SetArrayField(TEXT("scopes"), RemoteToolStrings(Choice.Scopes));
	Out->SetArrayField(TEXT("folders"), RemoteToolStrings(Choice.Paths));
	Out->SetStringField(TEXT("message"), FString::Printf(
		TEXT("The first app that uses this link is signed in and may %s; then it works for no one else. Paste it within %d %s into "
			"ChatGPT (Plugins, Add, Add custom MCP server, as its Server URL with OAuth) or claude.ai (Customize, Connectors, "
			"Add custom connector)."),
		*McpRemoteStore::InWords(Choice), FMath::RoundToInt32(Minutes), FMath::RoundToInt32(Minutes) == 1 ? TEXT("minute") : TEXT("minutes")));
	return Out;
}

TSharedPtr<FJsonObject> ListRemoteApps()
{
	TArray<TSharedPtr<FJsonValue>> Rows;
	for (const FMcpRemoteGrant& Grant : McpRemoteStore::ListGrants())
	{
		const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("id"), Grant.Id);
		Row->SetStringField(TEXT("name"), Grant.ClientName);
		Row->SetStringField(TEXT("clientId"), Grant.ClientId);
		Row->SetArrayField(TEXT("scopes"), RemoteToolStrings(Grant.Choice.Scopes));
		Row->SetArrayField(TEXT("folders"), RemoteToolStrings(Grant.Choice.Paths));
		Row->SetStringField(TEXT("approvedBy"), Grant.ApprovedBy);
		Row->SetStringField(TEXT("approvedAt"), FDateTime::FromUnixTimestamp(Grant.CreatedAt).ToIso8601());
		Row->SetStringField(TEXT("lastUsedAt"), FDateTime::FromUnixTimestamp(Grant.LastUsedAt).ToIso8601());
		Rows.Add(MakeShared<FJsonValueObject>(Row));
	}
	const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetBoolField(TEXT("success"), true);
	Out->SetArrayField(TEXT("apps"), Rows);
	Out->SetStringField(TEXT("message"), FString::Printf(TEXT("%d app(s) signed in."), Rows.Num()));
	return Out;
}

TSharedPtr<FJsonObject> RevokeRemoteApp(const TSharedPtr<FJsonObject>& Args)
{
	FString Id;
	if (Args.IsValid())
	{
		Args->TryGetStringField(TEXT("id"), Id);
	}
	int32 Revoked = 0;
	int32 Unsaved = 0;
	bool bSaved = true;
	if (!Id.IsEmpty())
	{
		if (!McpRemoteStore::RevokeGrant(Id, &bSaved))
		{
			return RemoteToolRefusal(TEXT("APP_NOT_FOUND"), FString::Printf(TEXT("No app %s is signed in (list_remote_apps lists them)."), *Id.Left(64)));
		}
		Revoked = 1;
		Unsaved = bSaved ? 0 : 1;
	}
	else
	{
		for (const FMcpRemoteGrant& Grant : McpRemoteStore::ListGrants())
		{
			Revoked += McpRemoteStore::RevokeGrant(Grant.Id, &bSaved) ? 1 : 0;
			Unsaved += bSaved ? 0 : 1;
		}
		McpRemoteStore::ClearLinks();
	}
	if (Unsaved > 0)
	{
		// Out of use here already, but a restart would read them from the grants file again: the owner retries.
		const FString Text = FString::Printf(TEXT("%d app(s) are signed out in this editor, but Saved/MCP/remote-access.json could ")
			TEXT("not be written, so a restart would sign them in again. Free the file (disk space, permissions) and run this again."), Unsaved);
		const TSharedPtr<FJsonObject> Refused = RemoteToolRefusal(TEXT("SIGN_OUT_NOT_SAVED"), Text);
		Refused->SetStringField(TEXT("message"), Text);
		return Refused;
	}
	const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetBoolField(TEXT("success"), true);
	Out->SetNumberField(TEXT("revoked"), Revoked);
	Out->SetStringField(TEXT("message"), FString::Printf(TEXT("%d app(s) signed out."), Revoked));
	return Out;
}
}

namespace McpRemoteAccess
{
TSharedPtr<FJsonObject> ToolReply(const FString& Action, const TSharedPtr<FJsonObject>& Args)
{
	if (Action == TEXT("get_remote_access"))
	{
		return RemoteAccessStatus();
	}
	if (Action == TEXT("create_connect_link"))
	{
		return CreateConnectLink(Args);
	}
	if (Action == TEXT("list_remote_apps"))
	{
		return ListRemoteApps();
	}
	return Action == TEXT("revoke_remote_app") ? RevokeRemoteApp(Args) : nullptr;
}
}
