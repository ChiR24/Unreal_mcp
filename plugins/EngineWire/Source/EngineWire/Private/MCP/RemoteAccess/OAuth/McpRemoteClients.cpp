#include "MCP/RemoteAccess/OAuth/McpRemoteClients.h"

#include "HAL/PlatformTime.h"
#include "Internationalization/LocKeyFuncs.h"
#include "MCP/RemoteAccess/McpRemoteConfig.h"
#include "MCP/RemoteAccess/Net/McpRemoteHttp.h"
#include "Misc/ScopeLock.h"

namespace
{
constexpr double DocumentLifeSeconds = 600.0;
constexpr int32 MaxDocumentBytes = 16384;
constexpr int32 MaxCached = 64;
constexpr int32 MaxFetchesPerMinute = 30;

struct FCachedDocument
{
	FMcpRemoteClient Client;
	double FetchedAt = 0.0;
};

struct FClientsCache
{
	FCriticalSection Mutex;
	TMap<FString, FCachedDocument, FDefaultSetAllocator, FLocKeyMapFuncs<FCachedDocument>> Documents;  // by client_id, exactly
	TArray<double> Fetches;
};

FClientsCache& ClientsCache()
{
	static FClientsCache Instance;
	return Instance;
}

// Draft-ietf-oauth-client-id-metadata-document 3: https, a path, no fragment, user info, query, or dot segments.
bool IsMetadataUrl(const FString& Url)
{
	FString Authority, Path;
	if (!Url.StartsWith(TEXT("https://")) || Url.Len() > 2048 || Url.Contains(TEXT("#")) || Url.Contains(TEXT("?"))
		|| !Url.Mid(8).Split(TEXT("/"), &Authority, &Path) || Authority.IsEmpty() || Authority.Contains(TEXT("@"))
		|| Path.IsEmpty())
	{
		return false;
	}
	TArray<FString> Segments;
	Path.ParseIntoArray(Segments, TEXT("/"), false);
	return !Segments.ContainsByPredicate([](const FString& S) { return S == TEXT(".") || S == TEXT(".."); });
}

// A shared budget on fetches a sign-in can cause: a stranger can make the editor fetch any public URL by naming it as
// a client_id, so not without limit.
bool TakeFetchLocked(FClientsCache& C)
{
	const double Now = FPlatformTime::Seconds();
	C.Fetches.RemoveAll([Now](double At) { return At + 60.0 < Now; });
	if (C.Fetches.Num() >= MaxFetchesPerMinute)
	{
		return false;
	}
	C.Fetches.Add(Now);
	return true;
}

bool ClientOfDocument(const FString& Url, const FJsonObject& Doc, FMcpRemoteClient& Out, FString& OutError)
{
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
	FString Host = Url.Mid(8);
	Host.Split(TEXT("/"), &Host, nullptr);
	Out.Name = McpRemoteClients::PrintableName(McpRemoteHttp::Str(Doc, TEXT("client_name")));
	Out.Name = Out.Name.IsEmpty() ? McpRemoteClients::PrintableName(Host) : Out.Name;
	return true;
}

}

namespace McpRemoteClients
{
FString PrintableName(const FString& Name)
{
	FString Out;
	for (const TCHAR Ch : Name.Left(100))
	{
		const uint32 Code = static_cast<uint32>(Ch);
		Out.AppendChar(Code < 32 || (Code >= 127 && Code < 160) || Code == 0x2028 || Code == 0x2029 ? TEXT(' ') : Ch);
	}
	return Out.TrimStartAndEnd();
}

bool Resolve(const FString& ClientId, FMcpRemoteClient& Out, FString& OutError)
{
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
		OutError = TEXT("a client_id URL must be https with a path, and no query, fragment or user info");
		return false;
	}
	FClientsCache& C = ClientsCache();
	{
		FScopeLock Lock(&C.Mutex);
		const FCachedDocument* Found = C.Documents.Find(ClientId);
		if (Found && Found->FetchedAt + DocumentLifeSeconds > FPlatformTime::Seconds())
		{
			Out = Found->Client;
			return true;
		}
		if (!TakeFetchLocked(C))
		{
			OutError = TEXT("too many client documents fetched in the last minute");
			return false;
		}
	}
	TSharedPtr<FJsonObject> Doc;
	if (!McpRemoteHttp::FetchJson(ClientId, MaxDocumentBytes, Doc, OutError) || !ClientOfDocument(ClientId, *Doc, Out, OutError))
	{
		OutError = TEXT("the client's metadata document: ") + OutError;
		return false;
	}
	FScopeLock Lock(&C.Mutex);
	if (C.Documents.Num() >= MaxCached)
	{
		C.Documents.Empty();
	}
	C.Documents.Add(ClientId, FCachedDocument{ Out, FPlatformTime::Seconds() });
	return true;
}

bool TakeFetchBudget()
{
	FClientsCache& C = ClientsCache();
	FScopeLock Lock(&C.Mutex);
	return TakeFetchLocked(C);
}
}
