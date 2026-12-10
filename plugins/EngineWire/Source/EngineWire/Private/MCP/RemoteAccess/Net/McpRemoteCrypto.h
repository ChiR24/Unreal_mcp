#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

// The cryptography the authorization server needs, over the engine's OpenSSL: a CSPRNG for every secret, SHA-256 for
// PKCE and for the stored form of each token, and JWS verification (RS256, ES256) for clients that sign in with a key.
namespace McpRemoteCrypto
{
	/** Count bytes from OpenSSL's CSPRNG; false when it could not give them (then no secret may be made). */
	bool RandomBytes(TArray<uint8>& Out, int32 Count);

	/** A new secret: Prefix + base64url of Bytes random bytes; empty when the CSPRNG failed. */
	FString NewSecret(const TCHAR* Prefix, int32 Bytes = 32);

	TArray<uint8> Sha256(const uint8* Data, int32 Length);

	/** base64url(SHA-256(UTF-8 text)), no padding: PKCE's S256 and the only form in which a token is kept. Empty when the
	 *  digest failed: where a hash is stored or looked up, TryHashOf says so instead. */
	FString HashOf(const FString& Text);
	/** HashOf, false when the digest could not be made (then no secret may be stored or looked up by it). */
	bool TryHashOf(const FString& Text, FString& OutHash);
	/** base64url(HMAC-SHA-256 of Text's UTF-8 under Key's UTF-8), no padding; false when the digest could not be made. */
	bool TryMacOf(const FString& Key, const FString& Text, FString& OutMac);

	FString Base64UrlEncode(const uint8* Data, int32 Length);
	bool Base64UrlDecode(const FString& In, TArray<uint8>& Out);

	/** Verifies Signature over SigningInput with one JWK: RS256 with an RSA key of 2048 bits or more, ES256 with P-256. */
	bool VerifyWithJwk(const FJsonObject& Jwk, const FString& Alg, const FString& SigningInput, const TArray<uint8>& Signature);

	/** Parses a compact JWS and verifies it with a key of the JWK set (by kid when the header names one). Only RS256 and
	 *  ES256 are taken: "none", HMAC and every unknown algorithm are refused. */
	bool VerifyJws(const FString& Compact, const FJsonObject& Jwks, TSharedPtr<FJsonObject>& OutHeader,
		TSharedPtr<FJsonObject>& OutPayload, FString& OutError);
}
