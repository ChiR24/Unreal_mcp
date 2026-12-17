// The token endpoint (RFC 6749 3.2 with PKCE and refresh rotation) and revocation (RFC 7009). Every request names and
// authenticates its client first, as the client registered or published it.
#include "MCP/RemoteAccess/OAuth/McpRemoteEndpoints.h"

#include "MCP/RemoteAccess/Net/McpRemoteHttp.h"
#include "MCP/RemoteAccess/OAuth/McpRemoteClients.h"
#include "MCP/RemoteAccess/OAuth/McpRemoteStore.h"
#include "MCP/Transport/McpNativeTransportConnectionTypes.h"

namespace
{
// The form a token or revocation request carries, with its client authenticated; an error reply otherwise.
bool ReadClientRequest(const FParsedHttpRequest& Request, TMap<FString, FString>& OutForm, FMcpRemoteClient& OutClient,
	FMcpRemoteReply& OutError)
{
	bool bRepeated = false;
	if (Request.Method != TEXT("POST")
		|| !Request.ContentType.StartsWith(TEXT("application/x-www-form-urlencoded"), ESearchCase::IgnoreCase))
	{
		OutError = McpRemoteHttp::OAuthError(400, TEXT("invalid_request"), TEXT("POST an application/x-www-form-urlencoded body"));
		return false;
	}
	OutForm = McpRemoteHttp::ParseForm(Request.Body, &bRepeated);
	if (bRepeated)
	{
		OutError = McpRemoteHttp::OAuthError(400, TEXT("invalid_request"), TEXT("a parameter is repeated"));
		return false;
	}
	FString Error;
	bool bTemporary = false;
	const FString ClientId = McpRemoteClients::ClientIdOf(OutForm, Request.Authorization);
	if (ClientId.IsEmpty() || !McpRemoteClients::Resolve(ClientId, OutClient, Error, &bTemporary)
		|| !McpRemoteClients::Authenticate(OutClient, OutForm, Request.Authorization, Error, &bTemporary))
	{
		Error = Error.IsEmpty() ? TEXT("client_id is missing") : Error;
		UE_LOG(LogMcpRemoteAccess, Warning, TEXT("Remote access: a token request's client was refused%s: %s"),
			bTemporary ? TEXT(" for now") : TEXT(""), *McpRemoteClients::PrintableText(Error, 300));
		// The editor's own failure is a 503, as in TokenRefusal: invalid_client would make the app drop its sign-in.
		OutError = bTemporary ? McpRemoteHttp::OAuthError(503, TEXT("temporarily_unavailable"), Error)
			: McpRemoteHttp::OAuthError(401, TEXT("invalid_client"), Error);
		return false;
	}
	return true;
}

// RFC 6749 5.2. The editor's own failure is a 503, which leaves the app its refresh token to try again with.
FMcpRemoteReply TokenRefusal(const FMcpRemoteTokenError& Error)
{
	switch (Error.Kind)
	{
	case FMcpRemoteTokenError::EKind::InvalidRequest:
		return McpRemoteHttp::OAuthError(400, TEXT("invalid_request"), Error.Text);
	case FMcpRemoteTokenError::EKind::InvalidScope:
		return McpRemoteHttp::OAuthError(400, TEXT("invalid_scope"), Error.Text);
	case FMcpRemoteTokenError::EKind::Unavailable:
		return McpRemoteHttp::OAuthError(503, TEXT("temporarily_unavailable"), Error.Text);
	case FMcpRemoteTokenError::EKind::InvalidGrant:
		break;
	}
	return McpRemoteHttp::OAuthError(400, TEXT("invalid_grant"), Error.Text);
}
}

namespace McpRemoteEndpoints
{
FMcpRemoteReply Token(const FParsedHttpRequest& Request)
{
	TMap<FString, FString> Form;
	FMcpRemoteClient Client;
	FMcpRemoteReply Refused;
	if (!ReadClientRequest(Request, Form, Client, Refused))
	{
		return Refused;
	}
	const FString GrantType = Form.FindRef(TEXT("grant_type"));
	FMcpRemoteTokens Tokens;
	FMcpRemoteTokenError Error;
	bool bIssued = false;
	if (GrantType == TEXT("authorization_code"))
	{
		bIssued = McpRemoteStore::RedeemCode(Form.FindRef(TEXT("code")), Client.ClientId, Form.FindRef(TEXT("redirect_uri")),
			Form.FindRef(TEXT("code_verifier")), Form.FindRef(TEXT("resource")), Tokens, Error);
	}
	else if (GrantType == TEXT("refresh_token"))
	{
		TArray<FString> Scopes;
		Form.FindRef(TEXT("scope")).ParseIntoArrayWS(Scopes);
		bIssued = McpRemoteStore::Refresh(Form.FindRef(TEXT("refresh_token")), Client.ClientId, Form.FindRef(TEXT("resource")),
			Scopes, Tokens, Error);
	}
	else
	{
		return McpRemoteHttp::OAuthError(400, TEXT("unsupported_grant_type"),
			TEXT("grant_type must be authorization_code or refresh_token"));
	}
	if (!bIssued)
	{
		UE_LOG(LogMcpRemoteAccess, Warning, TEXT("Remote access: %s's %s grant was refused: %s"), *Client.Name, *GrantType,
			*McpRemoteClients::PrintableText(Error.Text, 300));
		return TokenRefusal(Error);
	}
	const TSharedRef<FJsonObject> Reply = MakeShared<FJsonObject>();
	Reply->SetStringField(TEXT("access_token"), Tokens.AccessToken);
	Reply->SetStringField(TEXT("token_type"), TEXT("Bearer"));
	Reply->SetNumberField(TEXT("expires_in"), Tokens.ExpiresIn);
	Reply->SetStringField(TEXT("refresh_token"), Tokens.RefreshToken);
	Reply->SetStringField(TEXT("scope"), Tokens.Scope);
	return McpRemoteHttp::Json(200, Reply);
}

FMcpRemoteReply Revoke(const FParsedHttpRequest& Request)
{
	TMap<FString, FString> Form;
	FMcpRemoteClient Client;
	FMcpRemoteReply Refused;
	if (!ReadClientRequest(Request, Form, Client, Refused))
	{
		return Refused;
	}
	if (!McpRemoteStore::RevokeToken(Form.FindRef(TEXT("token")), Client.ClientId))
	{
		// RFC 7009 2.2.1: after a 503 the app takes the token as still valid and may revoke it again.
		return McpRemoteHttp::OAuthError(503, TEXT("temporarily_unavailable"),
			TEXT("the sign-out is in effect but could not be saved yet; revoke again"));
	}
	return McpRemoteHttp::Json(200, MakeShared<FJsonObject>());
}
}
