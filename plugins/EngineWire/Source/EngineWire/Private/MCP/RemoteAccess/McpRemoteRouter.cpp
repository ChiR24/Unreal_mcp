// What the remote door answers before the native transport sees a request: the Host check, OAuth metadata (RFC 9728,
// RFC 8414), the sign-in endpoints, and Bearer admission to the MCP endpoints.
#include "MCP/RemoteAccess/McpRemoteAccess.h"

#include "Core/Security/McpPrequeueGate.h"
#include "EngineWireSettings.h"
#include "MCP/RemoteAccess/McpRemoteConfig.h"
#include "MCP/RemoteAccess/Net/McpRemoteHttp.h"
#include "MCP/RemoteAccess/OAuth/McpRemoteClients.h"
#include "MCP/RemoteAccess/OAuth/McpRemoteEndpoints.h"
#include "MCP/RemoteAccess/OAuth/McpRemoteStore.h"
#include "MCP/Transport/McpNativeTransportConnectionTypes.h"

DEFINE_LOG_CATEGORY(LogMcpRemoteAccess);

namespace
{
const TCHAR* const PrmPrefix = TEXT("/.well-known/oauth-protected-resource");

TArray<TSharedPtr<FJsonValue>> JsonWords(std::initializer_list<const TCHAR*> Words)
{
	TArray<TSharedPtr<FJsonValue>> Out;
	for (const TCHAR* Word : Words)
	{
		Out.Add(MakeShared<FJsonValueString>(Word));
	}
	return Out;
}

FMcpRemoteReply TextReply(int32 Status, const FString& Text)
{
	FMcpRemoteReply Reply;
	Reply.Status = Status;
	Reply.ContentType = TEXT("text/plain; charset=utf-8");
	Reply.Body = Text;
	return Reply;
}

// RFC 9728 3.2: the metadata of the MCP endpoint at Path.
FMcpRemoteReply ProtectedResource(const FMcpRemoteConfig& Config, const FString& Path)
{
	const TSharedRef<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetStringField(TEXT("resource"), Config.Origin + Path);
	if (Config.bOAuth)
	{
		Out->SetArrayField(TEXT("authorization_servers"), { MakeShared<FJsonValueString>(Config.Origin) });
	}
	Out->SetArrayField(TEXT("scopes_supported"), JsonWords({ TEXT("read"), TEXT("write"), TEXT("destructive") }));
	Out->SetArrayField(TEXT("bearer_methods_supported"), JsonWords({ TEXT("header") }));
	Out->SetStringField(TEXT("resource_name"), TEXT("EngineWire: Unreal Editor"));  // no project name: anyone may read this
	return McpRemoteHttp::Json(200, Out);
}

// RFC 8414 2, with the client ID metadata document and RFC 9207 flags.
FMcpRemoteReply AuthorizationServer(const FMcpRemoteConfig& Config)
{
	const TSharedRef<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetStringField(TEXT("issuer"), Config.Origin);
	Out->SetStringField(TEXT("authorization_endpoint"), Config.Origin + TEXT("/oauth/authorize"));
	Out->SetStringField(TEXT("token_endpoint"), Config.Origin + TEXT("/oauth/token"));
	Out->SetStringField(TEXT("revocation_endpoint"), Config.Origin + TEXT("/oauth/revoke"));
	if (Config.bDynamicRegistration)
	{
		Out->SetStringField(TEXT("registration_endpoint"), Config.Origin + TEXT("/oauth/register"));
	}
	Out->SetArrayField(TEXT("response_types_supported"), JsonWords({ TEXT("code") }));
	Out->SetArrayField(TEXT("response_modes_supported"), JsonWords({ TEXT("query") }));
	Out->SetArrayField(TEXT("grant_types_supported"), JsonWords({ TEXT("authorization_code"), TEXT("refresh_token") }));
	Out->SetArrayField(TEXT("code_challenge_methods_supported"), JsonWords({ TEXT("S256") }));
	const TArray<TSharedPtr<FJsonValue>> Methods = JsonWords({ TEXT("none"), TEXT("private_key_jwt"),
		TEXT("client_secret_post"), TEXT("client_secret_basic") });
	Out->SetArrayField(TEXT("token_endpoint_auth_methods_supported"), Methods);
	Out->SetArrayField(TEXT("revocation_endpoint_auth_methods_supported"), Methods);
	Out->SetArrayField(TEXT("token_endpoint_auth_signing_alg_values_supported"), JsonWords({ TEXT("RS256"), TEXT("ES256") }));
	Out->SetArrayField(TEXT("scopes_supported"), JsonWords({ TEXT("read"), TEXT("write"), TEXT("destructive") }));
	Out->SetBoolField(TEXT("client_id_metadata_document_supported"), true);
	Out->SetBoolField(TEXT("authorization_response_iss_parameter_supported"), true);
	return McpRemoteHttp::Json(200, Out);
}

FString MetadataUrl(const FMcpRemoteConfig& Config, const FString& Path)
{
	return Config.Origin + PrmPrefix + Path;
}

// RFC 6750 3 with RFC 9728 5.1: where to learn how to sign in, and which scopes to ask for.
FMcpRemoteReply Unauthorized(const FMcpRemoteConfig& Config, const FString& Path, const FString& Error, const FString& Text)
{
	FString Challenge = FString::Printf(TEXT("Bearer resource_metadata=\"%s\", scope=\"read write destructive\""),
		*MetadataUrl(Config, Path));
	if (!Error.IsEmpty())
	{
		Challenge += FString::Printf(TEXT(", error=\"%s\", error_description=\"%s\""), *Error, *Text);
	}
	FMcpRemoteReply Reply = McpRemoteHttp::OAuthError(401, Error.IsEmpty() ? TEXT("invalid_request") : Error, Text);
	Reply.Headers.Add(TEXT("WWW-Authenticate"), Challenge);
	Reply.Headers.Add(TEXT("Access-Control-Expose-Headers"), TEXT("WWW-Authenticate"));
	return Reply;
}

FString BearerOf(const FString& Authorization)
{
	return Authorization.StartsWith(TEXT("Bearer "), ESearchCase::IgnoreCase) ? Authorization.Mid(7).TrimStartAndEnd()
		: FString();
}

// An MCP request: let through (true) with its Bearer token as the request's token, or answered in Out.
bool AdmitMcp(const FMcpRemoteConfig& Config, FParsedHttpRequest& Request, FMcpRemoteReply& Out)
{
	McpRemoteDoor::SetResource(Config.Origin + Request.Path);
	if (Request.Method == TEXT("OPTIONS"))
	{
		return true;  // a CORS preflight carries no credentials; the transport answers it for allowed origins
	}
	if (!Request.CapabilityToken.IsEmpty())
	{
		Out = Unauthorized(Config, Request.Path, TEXT("invalid_token"),
			TEXT("The capability token is never accepted over remote access: sign in, or send a scoped token as Bearer"));
		return false;
	}
	const FString Token = BearerOf(Request.Authorization);
	if (Token.IsEmpty())
	{
		Out = Unauthorized(Config, Request.Path, FString(), TEXT("Sign in to use this Unreal editor"));
		McpRemotePages::ShowToBrowser(Request, Out);
		return false;
	}
	if (!McpRemoteAccess::ResolvePrincipal(Token).bAuthenticated)
	{
		Out = Unauthorized(Config, Request.Path, TEXT("invalid_token"),
			TEXT("The token is unknown, expired, revoked, or for another address of this editor"));
		return false;
	}
	Request.CapabilityToken = Token;
	return true;
}

FMcpRemoteReply Preflight()
{
	FMcpRemoteReply Reply = TextReply(204, FString());
	Reply.Headers.Add(TEXT("Access-Control-Allow-Origin"), TEXT("*"));
	Reply.Headers.Add(TEXT("Access-Control-Allow-Methods"), TEXT("GET, POST, OPTIONS"));
	Reply.Headers.Add(TEXT("Access-Control-Allow-Headers"), TEXT("Authorization, Content-Type, MCP-Protocol-Version"));
	Reply.Headers.Add(TEXT("Access-Control-Max-Age"), TEXT("600"));
	return Reply;
}

bool RouteOAuth(const FParsedHttpRequest& Request, FMcpRemoteReply& Out)
{
	using FEndpoint = FMcpRemoteReply (*)(const FParsedHttpRequest&);
	static const TPair<const TCHAR*, FEndpoint> Endpoints[] = {
		{ TEXT("/oauth/authorize"), &McpRemoteEndpoints::Authorize }, { TEXT("/oauth/decide"), &McpRemoteEndpoints::Decide },
		{ TEXT("/oauth/wait"), &McpRemoteEndpoints::Wait }, { TEXT("/oauth/token"), &McpRemoteEndpoints::Token },
		{ TEXT("/oauth/revoke"), &McpRemoteEndpoints::Revoke }, { TEXT("/oauth/register"), &McpRemoteClients::Register } };
	for (const TPair<const TCHAR*, FEndpoint>& Endpoint : Endpoints)
	{
		if (Request.Path.Equals(Endpoint.Key, ESearchCase::CaseSensitive))
		{
			Out = Endpoint.Value(Request);
			return true;
		}
	}
	return false;
}
}

namespace McpRemoteAccess
{
bool Route(FParsedHttpRequest& Request, FMcpRemoteReply& OutReply)
{
	const FMcpRemoteConfig Config = McpRemoteConfig::Get();
	const FString& Path = Request.Path;
	if (!Config.bEnabled)
	{
		OutReply = TextReply(503, TEXT("Remote access is off in this Unreal editor."));
		return true;
	}
	if (!McpRemoteConfig::HostMatches(Request.Host, Config))
	{
		OutReply = TextReply(421, TEXT("This editor does not answer for that host name. Its address is in the editor, in Tools > ")
			TEXT("Connect AI Apps."));
		return true;
	}
	if (McpRemoteConfig::IsMcpPath(Path))
	{
		return !AdmitMcp(Config, Request, OutReply);
	}
	const FString PrmPath = Path.StartsWith(PrmPrefix, ESearchCase::CaseSensitive) ? Path.Mid(FCString::Strlen(PrmPrefix)) : FString();
	if (Request.Method == TEXT("OPTIONS"))
	{
		OutReply = Preflight();
	}
	else if (Path.Equals(PrmPrefix, ESearchCase::CaseSensitive) || McpRemoteConfig::IsMcpPath(PrmPath))
	{
		OutReply = ProtectedResource(Config, PrmPath.IsEmpty() ? FString(TEXT("/mcp")) : PrmPath);
	}
	else if (Config.bOAuth && (Path.Equals(TEXT("/.well-known/oauth-authorization-server"), ESearchCase::CaseSensitive)
		|| Path.Equals(TEXT("/.well-known/openid-configuration"), ESearchCase::CaseSensitive)))
	{
		OutReply = AuthorizationServer(Config);
	}
	else if (Path == TEXT("/"))
	{
		OutReply = McpRemoteHttp::Html(200, McpRemotePages::Home(Config));
	}
	else if (!Config.bOAuth || !RouteOAuth(Request, OutReply))
	{
		OutReply = TextReply(404, TEXT("Not Found"));
	}
	return true;
}

FMcpCapabilityPrincipal ResolvePrincipal(const FString& Token)
{
	const FMcpRemoteConfig Config = McpRemoteConfig::Get();
	FMcpCapabilityPrincipal Principal;
	if (Config.bEnabled && Config.bOAuth && Token.StartsWith(TEXT("ewa_")))
	{
		Principal = McpRemoteStore::ResolveAccess(Token, McpRemoteDoor::CurrentResource());
	}
	else if (Config.bEnabled && Config.bScopedTokens && !Token.IsEmpty() && !Token.StartsWith(TEXT("ewa_")))
	{
		FMcpPrincipalResolveRequest Request;
		Request.PresentedToken = Token;
		Request.bRequireToken = true;
		Request.bIsLoopback = false;
		Principal = McpCapabilityPrincipal::Resolve(Request, *GetDefault<UEngineWireSettings>());
		// The capability token is all-powerful: it never works here, under whichever setting it came from.
		const bool bScoped = Principal.bAuthenticated && !Principal.bDeprecated && Principal.Identity.StartsWith(TEXT("scoped:"))
			&& !Principal.Scopes.Contains(EMcpCapabilityScope::Admin);
		Principal = bScoped ? Principal : FMcpCapabilityPrincipal();
	}
	Principal.bRemote = true;
	return Principal;
}

bool Admits(const FMcpRemoteConfig& Config, const FString& Identity)
{
	if (!Config.bAsked)
	{
		return false;
	}
	if (Identity.StartsWith(TEXT("oauth:"), ESearchCase::CaseSensitive))
	{
		return Config.bOAuth && McpRemoteStore::HasGrant(Identity.RightChop(6));
	}
	return Config.bScopedTokens && Identity.StartsWith(TEXT("scoped:"), ESearchCase::CaseSensitive);
}

bool MayNoLongerRun(const FString& RequestId)
{
	FMcpCapabilityPrincipal Caller;
	// A test that switched the settings for a moment ends no app (as in CleanupStaleRequests).
	return McpPrequeueGate::FindRequestPrincipal(RequestId, Caller) && Caller.bRemote && !McpRemoteConfig::SettingsUnderTest()
		&& !Admits(McpRemoteConfig::Get(), Caller.Identity);
}

bool IsAllowedRemoteOrigin(const FString& Origin)
{
	const FString Clean = McpRemoteHttp::OriginOf(Origin);
	FString Host = Clean.Mid(Clean.Find(TEXT("://")) + 3);
	return !Clean.IsEmpty() && Clean.Equals(Origin.TrimStartAndEnd(), ESearchCase::IgnoreCase)
		&& (Clean.StartsWith(TEXT("https://")) || McpRemoteConfig::IsLoopbackHost(Host));
}

bool RefuseOnLocalDoor(const FParsedHttpRequest& Request, bool bTokenPresented, FMcpRemoteReply& OutReply)
{
	// A request that names the public address was sent here by a tunnel pointed at the wrong port. A loopback public
	// address is named by direct clients on this machine too, so there only a forwarded request is turned away here.
	const FMcpRemoteConfig Config = McpRemoteConfig::Get();
	if (McpRemoteConfig::NamesRemoteDoor(Request.Host, Request.bForwarded, Config))
	{
		OutReply = TextReply(421, FString::Printf(TEXT("This is the editor's local MCP port. Point the tunnel at the Remote ")
			TEXT("Access Port (%d) instead."), Config.Port));
		return true;
	}
	// Token-free requests on this port act as the loopback principal: only a client on this machine, naming this
	// machine, may make one. A proxy or tunnel in front (or a page that rebinds its DNS name here) sends the token.
	if (!bTokenPresented && (Request.bForwarded || !McpRemoteConfig::IsLoopbackHost(Request.Host)))
	{
		OutReply = TextReply(421, TEXT("A request forwarded to this port, or naming another host, needs the capability ")
			TEXT("token. Cloud AI apps connect through remote access."));
		return true;
	}
	return false;
}
}
