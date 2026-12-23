// Dynamic Client Registration (RFC 7591): an app registers itself into the registry (McpRemoteRegistry). A registered
// app names itself: nothing it registers is trusted beyond the redirect URIs its sign-ins must use.
#include "MCP/RemoteAccess/OAuth/McpRemoteClients.h"

#include "MCP/RemoteAccess/McpRemoteConfig.h"
#include "MCP/RemoteAccess/Net/McpRemoteCrypto.h"
#include "MCP/RemoteAccess/Net/McpRemoteHttp.h"
#include "MCP/RemoteAccess/OAuth/McpRemoteRegistry.h"
#include "MCP/Transport/McpNativeTransportConnectionTypes.h"
#include "Misc/DateTime.h"

namespace
{
FMcpRemoteReply MetadataError(const TCHAR* Error, const FString& Description)
{
	return McpRemoteHttp::OAuthError(400, Error, Description);
}
}

namespace McpRemoteClients
{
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
	Client.RedirectUris = McpRemoteRegistry::Strings(*Body, TEXT("redirect_uris"), bValid);
	if (!bValid || Client.RedirectUris.Num() == 0
		|| Client.RedirectUris.ContainsByPredicate([](const FString& Uri) { return !McpRemoteHttp::IsAcceptableRedirect(Uri); }))
	{
		return MetadataError(TEXT("invalid_redirect_uri"), TEXT("redirect_uris must list https or loopback http URIs"));
	}
	const TArray<FString> Grants = McpRemoteRegistry::Strings(*Body, TEXT("grant_types"), bValid);
	const TArray<FString> Responses = McpRemoteRegistry::Strings(*Body, TEXT("response_types"), bValid);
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
	Client.RegisteredAt = FDateTime::UtcNow().ToUnixTimestamp();
	Client.bSelfRegistered = true;
	if (Client.ClientId.IsEmpty() || (Client.AuthMethod != TEXT("none") && Secret.IsEmpty()))
	{
		return McpRemoteHttp::OAuthError(500, TEXT("server_error"), TEXT("the editor could not draw random bytes"));
	}
	if (!Secret.IsEmpty() && !McpRemoteCrypto::TryHashOf(Secret, Client.SecretHash))
	{
		return McpRemoteHttp::OAuthError(500, TEXT("server_error"), TEXT("the editor could not hash the client secret"));
	}
	switch (McpRemoteRegistry::Add(Client))
	{
	case McpRemoteRegistry::EAdded::TooMany:
		return McpRemoteHttp::OAuthError(429, TEXT("invalid_request"), TEXT("too many registrations this minute; try again shortly"));
	case McpRemoteRegistry::EAdded::Full:
		UE_LOG(LogMcpRemoteAccess, Warning, TEXT("Remote access: an app could not register: every registered app is still ")
			TEXT("signed in (sign one out in Tools > Connect AI Apps to make room)"));
		return McpRemoteHttp::OAuthError(503, TEXT("temporarily_unavailable"),
			TEXT("this editor keeps 64 registered apps and every one is still signed in"));
	case McpRemoteRegistry::EAdded::NotSaved:
		return McpRemoteHttp::OAuthError(500, TEXT("server_error"), TEXT("the editor could not save the registration"));
	case McpRemoteRegistry::EAdded::Added:
		break;
	}
	const TSharedRef<FJsonObject> Reply = McpRemoteRegistry::ClientJson(Client);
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
