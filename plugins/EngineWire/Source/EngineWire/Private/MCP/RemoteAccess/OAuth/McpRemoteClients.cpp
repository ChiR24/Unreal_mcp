#include "MCP/RemoteAccess/OAuth/McpRemoteClients.h"

#include "MCP/RemoteAccess/McpRemoteConfig.h"
#include "MCP/RemoteAccess/Net/McpRemoteHttp.h"
#include "MCP/RemoteAccess/OAuth/McpRemoteStore.h"
#include "Misc/DateTime.h"

namespace
{
constexpr double MetadataLifeSeconds = 600.0;

bool IsUnprintable(TCHAR Ch)
{
	const uint32 Code = static_cast<uint32>(Ch);
	return Code < 32 || (Code >= 127 && Code < 160) || Code == 0x2028 || Code == 0x2029;
}

// A URL the editor may fetch for an app: no space, control character or line break anywhere, so neither the request it
// sends nor a log line naming it can be split.
bool IsPlainUrl(const FString& Url)
{
	for (const TCHAR Ch : Url)
	{
		if (Ch == TEXT(' ') || IsUnprintable(Ch))
		{
			return false;
		}
	}
	return true;
}

// Draft-ietf-oauth-client-id-metadata-document 3: https, a path, no fragment, user info, query, or dot segments.
bool IsMetadataUrl(const FString& Url)
{
	FString Authority, Path;
	if (!Url.StartsWith(TEXT("https://")) || Url.Len() > 2048 || !IsPlainUrl(Url) || Url.Contains(TEXT("#"))
		|| Url.Contains(TEXT("?"))
		|| !Url.Mid(8).Split(TEXT("/"), &Authority, &Path) || Authority.IsEmpty() || Authority.Contains(TEXT("@"))
		|| Path.IsEmpty())
	{
		return false;
	}
	TArray<FString> Segments;
	Path.ParseIntoArray(Segments, TEXT("/"), false);
	return !Segments.ContainsByPredicate([](const FString& S) { return S == TEXT(".") || S == TEXT(".."); });
}

bool ClientOfDocument(const FString& Url, const FJsonObject& Doc, FMcpRemoteClient& Out, FString& OutError)
{
	Out = FMcpRemoteClient();
	Out.ClientId = Url;
	Out.AuthMethod = McpRemoteHttp::Str(Doc, TEXT("token_endpoint_auth_method"));
	Out.AuthMethod = Out.AuthMethod.IsEmpty() ? TEXT("none") : Out.AuthMethod;
	const TArray<TSharedPtr<FJsonValue>>* Uris = nullptr;
	if (!McpRemoteHttp::Str(Doc, TEXT("client_id")).Equals(Url, ESearchCase::CaseSensitive))
	{
		OutError = TEXT("the metadata document's client_id is not the URL it was fetched from");
		return false;
	}
	if (Doc.HasField(TEXT("client_secret")) || (Out.AuthMethod != TEXT("none") && Out.AuthMethod != TEXT("private_key_jwt")))
	{
		OutError = TEXT("a client metadata document may not use a shared secret (none or private_key_jwt only)");
		return false;
	}
	if (!Doc.TryGetArrayField(TEXT("redirect_uris"), Uris) || Uris->Num() == 0 || Uris->Num() > 16)
	{
		OutError = TEXT("the metadata document lists no redirect_uris");
		return false;
	}
	for (const TSharedPtr<FJsonValue>& Value : *Uris)
	{
		FString Uri;
		if (!Value.IsValid() || !Value->TryGetString(Uri) || !McpRemoteHttp::IsAcceptableRedirect(Uri))
		{
			OutError = TEXT("a redirect_uri in the metadata document is not https or loopback http");
			return false;
		}
		Out.RedirectUris.Add(Uri);
	}
	const TSharedPtr<FJsonObject>* Jwks = nullptr;
	Out.Jwks = Doc.TryGetObjectField(TEXT("jwks"), Jwks) ? *Jwks : nullptr;
	Out.JwksUri = McpRemoteHttp::Str(Doc, TEXT("jwks_uri"));
	if (Out.AuthMethod == TEXT("private_key_jwt") && !Out.Jwks.IsValid() && !Out.JwksUri.StartsWith(TEXT("https://")))
	{
		OutError = TEXT("a private_key_jwt client must publish jwks or an https jwks_uri");
		return false;
	}
	if (!IsPlainUrl(Out.JwksUri) || Out.JwksUri.Len() > 2048)
	{
		OutError = TEXT("the jwks_uri has a space, a control character or a line break, or is over 2048 characters");
		return false;
	}
	FString Host = Url.Mid(8);
	Host.Split(TEXT("/"), &Host, nullptr);
	Out.Name = McpRemoteClients::PrintableName(McpRemoteHttp::Str(Doc, TEXT("client_name")));
	Out.Name = Out.Name.IsEmpty() ? McpRemoteClients::PrintableName(Host) : Out.Name;
	return true;
}

}

namespace McpRemoteClients
{
FString PrintableText(const FString& Text, int32 MaxChars)
{
	FString Out;
	for (const TCHAR Ch : Text.Left(MaxChars))
	{
		Out.AppendChar(IsUnprintable(Ch) ? TEXT(' ') : Ch);
	}
	return Out.TrimStartAndEnd();
}

FString PrintableUrl(const FString& Url)
{
	int32 Host = Url.Find(TEXT("://"));
	Host = Host == INDEX_NONE ? 0 : Host + 3;
	int32 End = Host;
	while (End < Url.Len() && Url[End] != TEXT('?') && Url[End] != TEXT('#'))
	{
		++End;
	}
	int32 Path = Host;
	int32 UserInfoEnd = Host;
	for (; Path < End && Url[Path] != TEXT('/'); ++Path)
	{
		UserInfoEnd = Url[Path] == TEXT('@') ? Path + 1 : UserInfoEnd;
	}
	return PrintableText(Url.Left(Host) + Url.Mid(UserInfoEnd, End - UserInfoEnd), 300);
}

FString PrintableName(const FString& Name)
{
	return PrintableText(Name, 100);
}

bool Resolve(const FString& ClientId, FMcpRemoteClient& Out, FString& OutError, bool* bOutTemporary)
{
	if (bOutTemporary)
	{
		*bOutTemporary = false;
	}
	if (!ClientId.StartsWith(TEXT("https://")))
	{
		if (FindRegistered(ClientId, Out))
		{
			// Turning Allow Self-Registered Apps off ends such apps' sign-ins and renewals too, not only new registrations.
			if (McpRemoteConfig::Get().bDynamicRegistration)
			{
				return true;
			}
			OutError = TEXT("this editor no longer takes self-registered apps (Allow Self-Registered Apps is off)");
			return false;
		}
		OutError = TEXT("client_id is neither a metadata document URL nor a client registered with this editor");
		return false;
	}
	if (!IsMetadataUrl(ClientId))
	{
		OutError = TEXT("a client_id URL must be https with a path, and no query, fragment, user info, space or control ")
			TEXT("character");
		return false;
	}
	bool bFetchFailed = false;
	const TSharedPtr<FJsonObject> Doc = FetchDocument(ClientId, ClientId, MetadataLifeSeconds, OutError, bFetchFailed);
	if (!Doc.IsValid() || !ClientOfDocument(ClientId, *Doc, Out, OutError))
	{
		// Without any document, the cause is the editor's own (a fetch that failed, its fetch limits) as often as the
		// app's, so the app is told to try again rather than that it is unknown.
		if (bOutTemporary)
		{
			*bOutTemporary = !Doc.IsValid();
		}
		OutError = TEXT("the client's metadata document: ") + OutError;
		return false;
	}
	Out.bEarlierDocument = bFetchFailed;
	return true;
}

TArray<FString> SignedInClients()
{
	// A grant unused for Sign-In Days can no longer renew (McpRemoteStore::Refresh revokes it then).
	const int64 Oldest = FDateTime::UtcNow().ToUnixTimestamp() - McpRemoteConfig::Get().SignInSeconds;
	TArray<FString> Out;
	for (const FMcpRemoteGrant& Grant : McpRemoteStore::ListGrants())
	{
		if (Grant.LastUsedAt >= Oldest)
		{
			Out.Add(Grant.ClientId);
		}
	}
	return Out;
}
}
