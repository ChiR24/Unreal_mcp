#include "MCP/RemoteAccess/Net/McpRemoteCrypto.h"

#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
TSharedPtr<FJsonObject> DecodeJsonPart(const FString& Part)
{
	TArray<uint8> Bytes;
	if (!McpRemoteCrypto::Base64UrlDecode(Part, Bytes) || Bytes.Num() == 0)
	{
		return nullptr;
	}
	const FUTF8ToTCHAR Text(reinterpret_cast<const ANSICHAR*>(Bytes.GetData()), Bytes.Num());
	TSharedPtr<FJsonObject> Object;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(FString(Text.Length(), Text.Get()));
	return FJsonSerializer::Deserialize(Reader, Object) ? Object : nullptr;
}

// JOSE names and values (alg, kid, kty, use) compare exactly (RFC 7515 4.1, RFC 7517 4); FString's == ignores case.
bool JoseEquals(const FString& A, const TCHAR* B)
{
	return A.Equals(B, ESearchCase::CaseSensitive);
}

// Whether a JWK may verify this header's signature: its type fits the algorithm, and the kid, alg and use it declares
// (each optional) agree with the header.
bool KeyFits(const FJsonObject& Key, const FString& Alg, const FString& Kid)
{
	FString Kty, KeyKid, KeyAlg, Use;
	Key.TryGetStringField(TEXT("kty"), Kty);
	const bool bType = (JoseEquals(Alg, TEXT("RS256")) && JoseEquals(Kty, TEXT("RSA")))
		|| (JoseEquals(Alg, TEXT("ES256")) && JoseEquals(Kty, TEXT("EC")));
	const bool bKid = Kid.IsEmpty() || (Key.TryGetStringField(TEXT("kid"), KeyKid) && JoseEquals(KeyKid, *Kid));
	const bool bAlg = !Key.TryGetStringField(TEXT("alg"), KeyAlg) || JoseEquals(KeyAlg, *Alg);
	const bool bUse = !Key.TryGetStringField(TEXT("use"), Use) || JoseEquals(Use, TEXT("sig"));
	return bType && bKid && bAlg && bUse;
}
}

namespace McpRemoteCrypto
{
bool VerifyJws(const FString& Compact, const FJsonObject& Jwks, TSharedPtr<FJsonObject>& OutHeader,
	TSharedPtr<FJsonObject>& OutPayload, FString& OutError)
{
	TArray<FString> Parts;
	Compact.ParseIntoArray(Parts, TEXT("."), false);
	if (Compact.Len() > 16384 || Parts.Num() != 3)
	{
		OutError = TEXT("the assertion is not a compact JWS");
		return false;
	}
	OutHeader = DecodeJsonPart(Parts[0]);
	OutPayload = DecodeJsonPart(Parts[1]);
	TArray<uint8> Signature;
	if (!OutHeader.IsValid() || !OutPayload.IsValid() || !Base64UrlDecode(Parts[2], Signature))
	{
		OutError = TEXT("the assertion's header, claims or signature do not decode");
		return false;
	}
	FString Alg, Kid;
	OutHeader->TryGetStringField(TEXT("alg"), Alg);
	OutHeader->TryGetStringField(TEXT("kid"), Kid);
	// A critical extension this server does not know must not be ignored (RFC 7515 4.1.11).
	if ((!JoseEquals(Alg, TEXT("RS256")) && !JoseEquals(Alg, TEXT("ES256"))) || OutHeader->HasField(TEXT("crit")))
	{
		OutError = FString::Printf(TEXT("assertion algorithm '%s' is not accepted (RS256 or ES256)"), *Alg.Left(16));
		return false;
	}
	const TArray<TSharedPtr<FJsonValue>>* Keys = nullptr;
	if (!Jwks.TryGetArrayField(TEXT("keys"), Keys) || !Keys)
	{
		OutError = TEXT("the client's key set has no keys");
		return false;
	}
	const FString SigningInput = Parts[0] + TEXT(".") + Parts[1];
	int32 Tried = 0;
	for (const TSharedPtr<FJsonValue>& Value : *Keys)
	{
		const TSharedPtr<FJsonObject>* KeyPtr = nullptr;
		if (!Value.IsValid() || !Value->TryGetObject(KeyPtr) || !KeyPtr || !KeyPtr->IsValid())
		{
			continue;
		}
		const TSharedPtr<FJsonObject>& Key = *KeyPtr;
		if (!KeyFits(*Key, Alg, Kid) || ++Tried > 8)
		{
			continue;
		}
		if (VerifyWithJwk(*Key, Alg, SigningInput, Signature))
		{
			return true;
		}
	}
	OutError = Tried == 0 ? TEXT("no key in the client's key set fits the assertion (kid, alg)")
		: TEXT("the assertion's signature does not verify");
	return false;
}
}
