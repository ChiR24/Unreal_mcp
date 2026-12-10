// How a token request's client proves who it is: a signed assertion checked against its published keys, a secret it
// registered, or nothing for a public client.
#include "MCP/RemoteAccess/OAuth/McpRemoteClients.h"

#include "Foundation/McpSecureTokenCompare.h"
#include "Internationalization/LocKeyFuncs.h"
#include "HAL/PlatformTime.h"
#include "MCP/RemoteAccess/McpRemoteConfig.h"
#include "MCP/RemoteAccess/Net/McpRemoteCrypto.h"
#include "MCP/RemoteAccess/Net/McpRemoteHttp.h"
#include "Misc/Base64.h"
#include "Misc/DateTime.h"
#include "Misc/ScopeLock.h"

namespace
{
constexpr double KeySetLifeSeconds = 600.0;
constexpr int32 MaxKeySetBytes = 16384;
constexpr int32 MaxRememberedAssertions = 4096;

struct FKeySet
{
	TSharedPtr<FJsonObject> Keys;
	double FetchedAt = 0.0;
};

struct FAuthState
{
	FCriticalSection Mutex;
	TMap<FString, FKeySet, FDefaultSetAllocator, FLocKeyMapFuncs<FKeySet>> KeySets;  // by jwks_uri, exactly
	TMap<FString, int64> SeenAssertions;        // client_id + jti -> exp
};

FAuthState& AuthState()
{
	static FAuthState Instance;
	return Instance;
}

// The client's JWK set: inline, or fetched from its jwks_uri (cached; Fresh refetches one older than a minute, for a
// key the client rotated in).
TSharedPtr<FJsonObject> ClientKeySet(const FMcpRemoteClient& Client, bool bFresh, FString& OutError)
{
	if (Client.Jwks.IsValid())
	{
		return Client.Jwks;
	}
	FAuthState& A = AuthState();
	{
		FScopeLock Lock(&A.Mutex);
		const FKeySet* Found = A.KeySets.Find(Client.JwksUri);
		const double Age = Found ? FPlatformTime::Seconds() - Found->FetchedAt : KeySetLifeSeconds;
		if (Found && Age < KeySetLifeSeconds && (!bFresh || Age < 60.0))
		{
			return Found->Keys;
		}
	}
	if (!McpRemoteClients::TakeFetchBudget())
	{
		OutError = TEXT("too many client documents fetched in the last minute");
		return nullptr;
	}
	TSharedPtr<FJsonObject> Keys;
	if (!McpRemoteHttp::FetchJson(Client.JwksUri, MaxKeySetBytes, Keys, OutError))
	{
		OutError = TEXT("the client's jwks_uri: ") + OutError;
		return nullptr;
	}
	FScopeLock Lock(&A.Mutex);
	if (A.KeySets.Num() >= 64)
	{
		A.KeySets.Empty();
	}
	A.KeySets.Add(Client.JwksUri, FKeySet{ Keys, FPlatformTime::Seconds() });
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
bool CheckAssertion(const FMcpRemoteClient& Client, const FString& Assertion, FString& OutError)
{
	TSharedPtr<FJsonObject> Header, Claims;
	TSharedPtr<FJsonObject> Keys = ClientKeySet(Client, false, OutError);
	bool bVerified = Keys.IsValid() && McpRemoteCrypto::VerifyJws(Assertion, *Keys, Header, Claims, OutError);
	if (!bVerified && Keys.IsValid() && !Client.JwksUri.IsEmpty())
	{
		Keys = ClientKeySet(Client, true, OutError);
		bVerified = Keys.IsValid() && McpRemoteCrypto::VerifyJws(Assertion, *Keys, Header, Claims, OutError);
	}
	if (!bVerified)
	{
		return false;
	}
	const int64 Now = FDateTime::UtcNow().ToUnixTimestamp();
	double Exp = 0.0, Nbf = 0.0;
	const FString Jti = McpRemoteHttp::Str(*Claims, TEXT("jti"));
	if (!McpRemoteHttp::Str(*Claims, TEXT("iss")).Equals(Client.ClientId, ESearchCase::CaseSensitive)
		|| !McpRemoteHttp::Str(*Claims, TEXT("sub")).Equals(Client.ClientId, ESearchCase::CaseSensitive)
		|| !AudienceFits(*Claims))
	{
		OutError = TEXT("the assertion's iss, sub or aud does not name this client and this server");
		return false;
	}
	if (!Claims->TryGetNumberField(TEXT("exp"), Exp) || Exp + 30.0 < Now || Exp > Now + 900.0
		|| (Claims->TryGetNumberField(TEXT("nbf"), Nbf) && Nbf > Now + 30.0))
	{
		OutError = TEXT("the assertion is expired, not yet valid, or valid for over 15 minutes");
		return false;
	}
	if (Jti.IsEmpty() || Jti.Len() > 256)
	{
		OutError = TEXT("the assertion has no jti");
		return false;
	}
	FAuthState& A = AuthState();
	FScopeLock Lock(&A.Mutex);
	for (auto It = A.SeenAssertions.CreateIterator(); It; ++It)
	{
		if (It.Value() + 30 < Now)
		{
			It.RemoveCurrent();
		}
	}
	const FString Key = Client.ClientId + TEXT(" ") + Jti;
	if (A.SeenAssertions.Contains(Key) || A.SeenAssertions.Num() >= MaxRememberedAssertions)
	{
		OutError = TEXT("this assertion was already used");
		return false;
	}
	A.SeenAssertions.Add(Key, static_cast<int64>(Exp));
	return true;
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
	FString& OutError)
{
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
		return CheckAssertion(Client, *Assertion, OutError);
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
