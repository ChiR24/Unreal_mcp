// How a token request's client proves who it is: a signed assertion checked against its published keys, a secret it
// registered, or nothing for a public client.
#include "MCP/RemoteAccess/OAuth/McpRemoteClients.h"

#include "Foundation/McpSecureTokenCompare.h"
#include "MCP/RemoteAccess/McpRemoteConfig.h"
#include "MCP/RemoteAccess/Net/McpRemoteCrypto.h"
#include "MCP/RemoteAccess/Net/McpRemoteHttp.h"
#include "MCP/RemoteAccess/OAuth/McpRemoteClientLimits.h"
#include "Misc/Base64.h"
#include "Misc/DateTime.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeLock.h"

namespace
{
constexpr double KeySetLifeSeconds = 600.0;

struct FAuthState
{
	FCriticalSection Mutex;
	FMcpRemoteAssertionLedger Assertions;
};

FAuthState& AuthState()
{
	static FAuthState Instance;
	return Instance;
}

// The client's JWK set: inline, or fetched from its jwks_uri (cached; Fresh refetches one older than a minute, for a
// key the client rotated in). bOutFetchFailed when the editor could not fetch it now (an older set may still come, which
// verifies no assertion).
TSharedPtr<FJsonObject> ClientKeySet(const FMcpRemoteClient& Client, bool bFresh, FString& OutError, bool& bOutFetchFailed)
{
	bOutFetchFailed = false;
	if (Client.Jwks.IsValid())
	{
		return Client.Jwks;
	}
	const TSharedPtr<FJsonObject> Keys = McpRemoteClients::FetchDocument(Client.JwksUri, Client.ClientId,
		bFresh ? 60.0 : KeySetLifeSeconds, OutError, bOutFetchFailed);
	if (!Keys.IsValid())
	{
		OutError = TEXT("the client's jwks_uri: ") + OutError;
	}
	return Keys;
}

bool AudienceFits(const FJsonObject& Claims)
{
	const FMcpRemoteConfig Config = McpRemoteConfig::Get();
	TArray<FString> Audiences;
	FString Single;
	if (!Claims.TryGetStringArrayField(TEXT("aud"), Audiences) && Claims.TryGetStringField(TEXT("aud"), Single))
	{
		Audiences.Add(Single);
	}
	const FString TokenEndpoint = Config.Origin + TEXT("/oauth/token");
	return Audiences.ContainsByPredicate([&Config, &TokenEndpoint](const FString& Aud)
		{ return Aud.Equals(Config.Origin, ESearchCase::CaseSensitive) || Aud.Equals(TokenEndpoint, ESearchCase::CaseSensitive); });
}

// RFC 7523 3: issued by and about the client, for this server, unexpired, short-lived, and never seen before.
// bOutTemporary when the cause is the editor's: keys it could not fetch now, or the room all clients share.
bool CheckAssertion(const FMcpRemoteClient& Client, const FString& Assertion, FString& OutError, bool& bOutTemporary)
{
	// The document names the app's keys, inline or by its jwks_uri: an earlier one may name one it has taken out since.
	if (Client.bEarlierDocument)
	{
		OutError = TEXT("the client's metadata document, which names its keys, could not be fetched now");
		bOutTemporary = true;
		return false;
	}
	TSharedPtr<FJsonObject> Header, Claims;
	bool bKeysFailed = false;
	TSharedPtr<FJsonObject> Keys = ClientKeySet(Client, false, OutError, bKeysFailed);
	bool bVerified = Keys.IsValid() && McpRemoteCrypto::VerifyJws(Assertion, *Keys, Header, Claims, OutError);
	if (!bVerified && Keys.IsValid() && !bKeysFailed && !Client.JwksUri.IsEmpty())
	{
		Keys = ClientKeySet(Client, true, OutError, bKeysFailed);
		bVerified = Keys.IsValid() && McpRemoteCrypto::VerifyJws(Assertion, *Keys, Header, Claims, OutError);
	}
	// Keys kept from an earlier fetch while the current set cannot be had verify nothing: the app may have taken one out
	// of its set since (a leaked key).
	if (!bVerified || bKeysFailed)
	{
		// With no keys, or only older ones while the current set could not be fetched, the app may well have signed
		// with a key it rotated in: not its failure.
		OutError = bVerified ? TEXT("the client's jwks_uri could not be fetched now") : OutError;
		bOutTemporary = bKeysFailed;
		return false;
	}
	double Exp = 0.0, Nbf = 0.0;
	const FString Jti = McpRemoteHttp::Str(*Claims, TEXT("jti"));
	if (!McpRemoteHttp::Str(*Claims, TEXT("iss")).Equals(Client.ClientId, ESearchCase::CaseSensitive)
		|| !McpRemoteHttp::Str(*Claims, TEXT("sub")).Equals(Client.ClientId, ESearchCase::CaseSensitive)
		|| !AudienceFits(*Claims))
	{
		OutError = TEXT("the assertion's iss, sub or aud does not name this client and this server");
		return false;
	}
	if (!Claims->TryGetNumberField(TEXT("exp"), Exp))
	{
		OutError = TEXT("the assertion has no exp");
		return false;
	}
	if (Jti.IsEmpty() || Jti.Len() > 256)
	{
		OutError = TEXT("the assertion has no jti");
		return false;
	}
	const TOptional<double> NotBefore = Claims->TryGetNumberField(TEXT("nbf"), Nbf) ? TOptional<double>(Nbf) : TOptional<double>();
	FAuthState& A = AuthState();
	FScopeLock Lock(&A.Mutex);
	// The time is read under the lock: the window check, the replay check and the marker all see the same moment.
	return A.Assertions.Take(Client.ClientId, Jti, Exp, NotBefore, FDateTime::UtcNow().ToUnixTimestamp(), OutError,
		&bOutTemporary);
}

bool ParseBasic(const FString& Authorization, FString& OutId, FString& OutSecret)
{
	FString Decoded;
	if (!Authorization.StartsWith(TEXT("Basic "), ESearchCase::IgnoreCase)
		|| !FBase64::Decode(Authorization.Mid(6).TrimStartAndEnd(), Decoded) || !Decoded.Split(TEXT(":"), &OutId, &OutSecret))
	{
		return false;
	}
	// RFC 6749 2.3.1: both halves are form-urlencoded before they are joined.
	OutId = McpRemoteHttp::UrlDecode(OutId);
	OutSecret = McpRemoteHttp::UrlDecode(OutSecret);
	return true;
}
}

namespace McpRemoteClients
{
bool Authenticate(const FMcpRemoteClient& Client, const TMap<FString, FString>& Form, const FString& Authorization,
	FString& OutError, bool* bOutTemporary)
{
	bool bTemporary = false;
	ON_SCOPE_EXIT
	{
		if (bOutTemporary)
		{
			*bOutTemporary = bTemporary;
		}
	};
	const FString* Assertion = Form.Find(TEXT("client_assertion"));
	const FString* FormId = Form.Find(TEXT("client_id"));
	const FString* FormSecret = Form.Find(TEXT("client_secret"));
	FString BasicId, BasicSecret;
	const bool bBasic = ParseBasic(Authorization, BasicId, BasicSecret);
	// RFC 6749 2.3: one way of authenticating per request.
	if ((Assertion ? 1 : 0) + (FormSecret ? 1 : 0) + (bBasic ? 1 : 0) > 1)
	{
		OutError = TEXT("the request authenticates the client in more than one way");
		return false;
	}
	if (FormId && !FormId->Equals(Client.ClientId, ESearchCase::CaseSensitive))
	{
		OutError = TEXT("client_id does not match the client being authenticated");
		return false;
	}
	if (Client.AuthMethod == TEXT("private_key_jwt"))
	{
		const FString* Type = Form.Find(TEXT("client_assertion_type"));
		if (!Assertion || !Type || *Type != TEXT("urn:ietf:params:oauth:client-assertion-type:jwt-bearer"))
		{
			OutError = TEXT("this client signs in with a signed assertion (private_key_jwt) and sent none");
			return false;
		}
		return CheckAssertion(Client, *Assertion, OutError, bTemporary);
	}
	if (Client.AuthMethod == TEXT("none"))
	{
		OutError = Assertion || FormSecret || bBasic ? TEXT("this client is public and may not send credentials")
			: FormId ? FString() : TEXT("client_id is missing");
		return OutError.IsEmpty();
	}
	// The secret comes the way the client registered it (RFC 7591 2): HTTP Basic, or the body.
	const bool bBasicMethod = Client.AuthMethod == TEXT("client_secret_basic");
	if (!bBasicMethod && Client.AuthMethod != TEXT("client_secret_post"))
	{
		OutError = TEXT("this client's registered authentication method is not supported");
		return false;
	}
	if (bBasicMethod ? !bBasic : !FormSecret)
	{
		OutError = bBasicMethod ? TEXT("this client registered client_secret_basic: send its secret with HTTP Basic")
			: TEXT("this client registered client_secret_post: send its secret as client_secret in the body");
		return false;
	}
	const FString Secret = bBasic ? BasicSecret : *FormSecret;
	if ((bBasic && !BasicId.Equals(Client.ClientId, ESearchCase::CaseSensitive)) || Secret.IsEmpty() || Client.SecretHash.IsEmpty()
		|| !McpConstantTimeTokenEquals(McpRemoteCrypto::HashOf(Secret), Client.SecretHash))
	{
		OutError = TEXT("the client secret is missing or wrong");
		return false;
	}
	return true;
}

FString ClientIdOf(const TMap<FString, FString>& Form, const FString& Authorization)
{
	FString BasicId, BasicSecret;
	if (const FString* Id = Form.Find(TEXT("client_id")))
	{
		return *Id;
	}
	if (ParseBasic(Authorization, BasicId, BasicSecret))
	{
		return BasicId;
	}
	// RFC 7523 3: an assertion's sub names its client. Read unverified here; Authenticate verifies it.
	const FString* Assertion = Form.Find(TEXT("client_assertion"));
	TArray<FString> Parts;
	TArray<uint8> Bytes;
	if (Assertion)
	{
		Assertion->ParseIntoArray(Parts, TEXT("."), false);
	}
	if (Parts.Num() != 3 || !McpRemoteCrypto::Base64UrlDecode(Parts[1], Bytes))
	{
		return FString();
	}
	const FUTF8ToTCHAR Text(reinterpret_cast<const ANSICHAR*>(Bytes.GetData()), Bytes.Num());
	const TSharedPtr<FJsonObject> Claims = McpRemoteHttp::ParseJsonObject(FString(Text.Length(), Text.Get()));
	return Claims.IsValid() ? McpRemoteHttp::Str(*Claims, TEXT("sub")) : FString();
}
}
