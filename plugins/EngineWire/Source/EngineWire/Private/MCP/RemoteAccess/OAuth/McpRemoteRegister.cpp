// Dynamic Client Registration (RFC 7591) and the registry it fills, kept in Saved/MCP/remote-clients.json. A registered
// app names itself: nothing it registers is trusted beyond the redirect URIs its sign-ins must use.
#include "MCP/RemoteAccess/OAuth/McpRemoteClients.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Internationalization/LocKeyFuncs.h"
#include "MCP/RemoteAccess/McpRemoteConfig.h"
#include "MCP/RemoteAccess/Net/McpRemoteCrypto.h"
#include "MCP/RemoteAccess/Net/McpRemoteHttp.h"
#include "MCP/Transport/McpNativeTransportConnectionTypes.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"

namespace
{
constexpr int32 MaxRegisteredClients = 64;
constexpr int32 MaxRegistrationsPerHour = 20;

struct FClientRegistry
{
	FCriticalSection Mutex;
	bool bLoaded = false;
	TMap<FString, FMcpRemoteClient, FDefaultSetAllocator, FLocKeyMapFuncs<FMcpRemoteClient>> Clients;  // by client_id, exactly
	TArray<double> Recent;
};

FClientRegistry& ClientRegistry()
{
	static FClientRegistry Instance;
	return Instance;
}

FString ClientRegistryPath()
{
	return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("MCP"), TEXT("remote-clients.json"));
}

TArray<FString> RegisteredStrings(const FJsonObject& Object, const TCHAR* Name, bool& bOutValid)
{
	TArray<FString> Out;
	const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
	if (!Object.HasField(Name))
	{
		return Out;
	}
	bOutValid &= Object.TryGetArrayField(Name, Values) && Values->Num() <= 16;
	for (int32 Index = 0; bOutValid && Index < Values->Num(); ++Index)
	{
		FString Item;
		bOutValid &= (*Values)[Index].IsValid() && (*Values)[Index]->TryGetString(Item);
		Out.Add(Item);
	}
	return Out;
}

TSharedRef<FJsonObject> ClientJson(const FMcpRemoteClient& Client)
{
	TArray<TSharedPtr<FJsonValue>> Uris;
	for (const FString& Uri : Client.RedirectUris)
	{
		Uris.Add(MakeShared<FJsonValueString>(Uri));
	}
	const TSharedRef<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetStringField(TEXT("client_id"), Client.ClientId);
	Out->SetStringField(TEXT("client_name"), Client.Name);
	Out->SetArrayField(TEXT("redirect_uris"), Uris);
	Out->SetStringField(TEXT("token_endpoint_auth_method"), Client.AuthMethod);
	Out->SetNumberField(TEXT("client_id_issued_at"), static_cast<double>(Client.RegisteredAt));
	return Out;
}

void LoadRegistryLocked(FClientRegistry& R)
{
	if (R.bLoaded)
	{
		return;
	}
	R.bLoaded = true;
	FString Text;
	const TSharedPtr<FJsonObject> Root = FFileHelper::LoadFileToString(Text, *ClientRegistryPath())
		? McpRemoteHttp::ParseJsonObject(Text) : nullptr;
	const TArray<TSharedPtr<FJsonValue>>* Clients = nullptr;
	if (!Root.IsValid() || !Root->TryGetArrayField(TEXT("clients"), Clients))
	{
		return;
	}
	for (const TSharedPtr<FJsonValue>& Value : *Clients)
	{
		const TSharedPtr<FJsonObject>* Object = nullptr;
		bool bValid = Value.IsValid() && Value->TryGetObject(Object);
		FMcpRemoteClient Client;
		if (bValid)
		{
			Client.ClientId = McpRemoteHttp::Str(**Object, TEXT("client_id"));
			Client.Name = McpRemoteHttp::Str(**Object, TEXT("client_name"));
			Client.RedirectUris = RegisteredStrings(**Object, TEXT("redirect_uris"), bValid);
			Client.AuthMethod = McpRemoteHttp::Str(**Object, TEXT("token_endpoint_auth_method"));
			Client.SecretHash = McpRemoteHttp::Str(**Object, TEXT("secret_hash"));
			double At = 0.0;
			(*Object)->TryGetNumberField(TEXT("client_id_issued_at"), At);
			Client.RegisteredAt = static_cast<int64>(At);
			Client.bSelfRegistered = true;
		}
		if (bValid && Client.ClientId.StartsWith(TEXT("ewd_")) && Client.RedirectUris.Num() > 0)
		{
			R.Clients.Add(Client.ClientId, MoveTemp(Client));
		}
	}
}

void SaveRegistryLocked(const FClientRegistry& R)
{
	TArray<TSharedPtr<FJsonValue>> Clients;
	for (const TPair<FString, FMcpRemoteClient>& Pair : R.Clients)
	{
		const TSharedRef<FJsonObject> Object = ClientJson(Pair.Value);
		Object->SetStringField(TEXT("secret_hash"), Pair.Value.SecretHash);
		Clients.Add(MakeShared<FJsonValueObject>(Object));
	}
	const TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetNumberField(TEXT("version"), 1);
	Root->SetArrayField(TEXT("clients"), Clients);
	const FString Path = ClientRegistryPath();
	const FString Temp = Path + TEXT(".tmp");
	if (!FFileHelper::SaveStringToFile(McpRemoteHttp::JsonText(Root), *Temp, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)
		|| !IFileManager::Get().Move(*Path, *Temp, true, true))
	{
		IFileManager::Get().Delete(*Temp, false, true, true);
		UE_LOG(LogMcpRemoteAccess, Warning, TEXT("EngineWire remote access: could not write %s"), *Path);
	}
}

FMcpRemoteReply MetadataError(const TCHAR* Error, const FString& Description)
{
	return McpRemoteHttp::OAuthError(400, Error, Description);
}

FString PrintableName(const FString& In)
{
	FString Out;
	for (const TCHAR Ch : In.Left(100))
	{
		Out.AppendChar(Ch < 32 || Ch == 127 ? TEXT(' ') : Ch);
	}
	return Out.TrimStartAndEnd();
}
}

namespace McpRemoteClients
{
bool FindRegistered(const FString& ClientId, FMcpRemoteClient& Out)
{
	FClientRegistry& R = ClientRegistry();
	FScopeLock Lock(&R.Mutex);
	LoadRegistryLocked(R);
	const FMcpRemoteClient* Found = R.Clients.Find(ClientId);
	if (Found)
	{
		Out = *Found;
	}
	return Found != nullptr;
}

FMcpRemoteReply Register(const FParsedHttpRequest& Request)
{
	const FMcpRemoteConfig Config = McpRemoteConfig::Get();
	if (!Config.bOAuth || !Config.bDynamicRegistration)
	{
		return McpRemoteHttp::OAuthError(404, TEXT("invalid_request"), TEXT("this editor does not take self-registered apps"));
	}
	const TSharedPtr<FJsonObject> Body = Request.ContentType.StartsWith(TEXT("application/json"), ESearchCase::IgnoreCase)
		? McpRemoteHttp::ParseJsonObject(Request.Body) : nullptr;
	if (Request.Method != TEXT("POST") || !Body.IsValid())
	{
		return MetadataError(TEXT("invalid_client_metadata"), TEXT("POST the client metadata as a JSON object"));
	}
	bool bValid = true;
	FMcpRemoteClient Client;
	Client.RedirectUris = RegisteredStrings(*Body, TEXT("redirect_uris"), bValid);
	if (!bValid || Client.RedirectUris.Num() == 0
		|| Client.RedirectUris.ContainsByPredicate([](const FString& Uri) { return !McpRemoteHttp::IsAcceptableRedirect(Uri); }))
	{
		return MetadataError(TEXT("invalid_redirect_uri"), TEXT("redirect_uris must list https or loopback http URIs"));
	}
	const TArray<FString> Grants = RegisteredStrings(*Body, TEXT("grant_types"), bValid);
	const TArray<FString> Responses = RegisteredStrings(*Body, TEXT("response_types"), bValid);
	Client.AuthMethod = McpRemoteHttp::Str(*Body, TEXT("token_endpoint_auth_method"));
	Client.AuthMethod = Client.AuthMethod.IsEmpty() ? TEXT("client_secret_basic") : Client.AuthMethod;
	const bool bKnownMethod = Client.AuthMethod == TEXT("none") || Client.AuthMethod == TEXT("client_secret_post")
		|| Client.AuthMethod == TEXT("client_secret_basic");
	if (!bValid || !bKnownMethod
		|| Grants.ContainsByPredicate([](const FString& G) { return G != TEXT("authorization_code") && G != TEXT("refresh_token"); })
		|| Responses.ContainsByPredicate([](const FString& T) { return T != TEXT("code"); }))
	{
		return MetadataError(TEXT("invalid_client_metadata"),
			TEXT("supported: authorization_code and refresh_token grants, the code response, and none or client_secret auth"));
	}
	const FString Secret = Client.AuthMethod == TEXT("none") ? FString() : McpRemoteCrypto::NewSecret(TEXT("ews_"));
	Client.ClientId = McpRemoteCrypto::NewSecret(TEXT("ewd_"), 16);
	Client.Name = PrintableName(McpRemoteHttp::Str(*Body, TEXT("client_name")));
	Client.Name = Client.Name.IsEmpty() ? TEXT("Unnamed app") : Client.Name;
	Client.SecretHash = Secret.IsEmpty() ? FString() : McpRemoteCrypto::HashOf(Secret);
	Client.RegisteredAt = FDateTime::UtcNow().ToUnixTimestamp();
	Client.bSelfRegistered = true;
	if (Client.ClientId.IsEmpty() || (Client.AuthMethod != TEXT("none") && Secret.IsEmpty()))
	{
		return McpRemoteHttp::OAuthError(500, TEXT("server_error"), TEXT("the editor could not draw random bytes"));
	}
	FClientRegistry& R = ClientRegistry();
	FScopeLock Lock(&R.Mutex);
	LoadRegistryLocked(R);
	const double Now = FPlatformTime::Seconds();
	R.Recent.RemoveAll([Now](double At) { return At + 3600.0 < Now; });
	if (R.Recent.Num() >= MaxRegistrationsPerHour)
	{
		return McpRemoteHttp::OAuthError(429, TEXT("invalid_request"), TEXT("too many registrations this hour"));
	}
	R.Recent.Add(Now);
	while (R.Clients.Num() >= MaxRegisteredClients)
	{
		FString Oldest;
		int64 OldestAt = MAX_int64;
		for (const TPair<FString, FMcpRemoteClient>& Pair : R.Clients)
		{
			Oldest = Pair.Value.RegisteredAt < OldestAt ? Pair.Key : Oldest;
			OldestAt = FMath::Min(OldestAt, Pair.Value.RegisteredAt);
		}
		R.Clients.Remove(Oldest);
	}
	R.Clients.Add(Client.ClientId, Client);
	SaveRegistryLocked(R);
	const TSharedRef<FJsonObject> Reply = ClientJson(Client);
	Reply->SetArrayField(TEXT("grant_types"), { MakeShared<FJsonValueString>(TEXT("authorization_code")),
		MakeShared<FJsonValueString>(TEXT("refresh_token")) });
	Reply->SetArrayField(TEXT("response_types"), { MakeShared<FJsonValueString>(TEXT("code")) });
	if (!Secret.IsEmpty())
	{
		Reply->SetStringField(TEXT("client_secret"), Secret);
		Reply->SetNumberField(TEXT("client_secret_expires_at"), 0);
	}
	return McpRemoteHttp::Json(201, Reply);
}
}
