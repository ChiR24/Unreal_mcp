#include "MCP/RemoteAccess/Net/McpRemoteCrypto.h"

#if WITH_SSL
#define UI OSSL_UI
#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#endif
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>
#include <openssl/x509.h>
#undef UI
#if PLATFORM_WINDOWS
#include "Windows/HideWindowsPlatformTypes.h"
#endif
#endif

namespace
{
const ANSICHAR* const Base64UrlAlphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";

void DerLength(TArray<uint8>& Out, int32 Length)
{
	if (Length >= 0x100)
	{
		Out.Append({ 0x82, static_cast<uint8>(Length >> 8), static_cast<uint8>(Length & 0xff) });
	}
	else if (Length >= 0x80)
	{
		Out.Append({ 0x81, static_cast<uint8>(Length) });
	}
	else
	{
		Out.Add(static_cast<uint8>(Length));
	}
}

TArray<uint8> DerTlv(uint8 Tag, const TArray<uint8>& Body)
{
	TArray<uint8> Out;
	Out.Add(Tag);
	DerLength(Out, Body.Num());
	Out.Append(Body);
	return Out;
}

// A DER INTEGER for an unsigned big-endian number: leading zeros dropped, one zero put back when the top bit is set.
TArray<uint8> DerUnsigned(const uint8* Data, int32 Length)
{
	int32 Skip = 0;
	while (Skip < Length - 1 && Data[Skip] == 0)
	{
		++Skip;
	}
	TArray<uint8> Body;
	if (Length > 0 && (Data[Skip] & 0x80) != 0)
	{
		Body.Add(0);
	}
	Body.Append(Data + Skip, Length - Skip);
	return DerTlv(0x02, Body);
}

FString JwkField(const FJsonObject& Object, const TCHAR* Name)
{
	FString Value;
	Object.TryGetStringField(Name, Value);
	return Value;
}

// SubjectPublicKeyInfo (RFC 5280) for the key a JWK describes; empty for any other kind of key.
TArray<uint8> SpkiOf(const FJsonObject& Jwk, const FString& Alg)
{
	TArray<uint8> Algorithm;
	TArray<uint8> Key;
	const FString Kty = JwkField(Jwk, TEXT("kty"));
	if (Alg.Equals(TEXT("RS256"), ESearchCase::CaseSensitive) && Kty.Equals(TEXT("RSA"), ESearchCase::CaseSensitive))
	{
		TArray<uint8> N, E;
		if (!McpRemoteCrypto::Base64UrlDecode(JwkField(Jwk, TEXT("n")), N)
			|| !McpRemoteCrypto::Base64UrlDecode(JwkField(Jwk, TEXT("e")), E) || N.Num() < 256 || N.Num() > 1024
			|| E.Num() == 0 || E.Num() > 8)
		{
			return {};
		}
		Algorithm = { 0x30, 0x0D, 0x06, 0x09, 0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 0x01, 0x01, 0x01, 0x05, 0x00 };
		TArray<uint8> Ints = DerUnsigned(N.GetData(), N.Num());
		Ints.Append(DerUnsigned(E.GetData(), E.Num()));
		Key = DerTlv(0x30, Ints);
	}
	else if (Alg.Equals(TEXT("ES256"), ESearchCase::CaseSensitive) && Kty.Equals(TEXT("EC"), ESearchCase::CaseSensitive)
		&& JwkField(Jwk, TEXT("crv")).Equals(TEXT("P-256"), ESearchCase::CaseSensitive))
	{
		TArray<uint8> X, Y;
		if (!McpRemoteCrypto::Base64UrlDecode(JwkField(Jwk, TEXT("x")), X)
			|| !McpRemoteCrypto::Base64UrlDecode(JwkField(Jwk, TEXT("y")), Y) || X.Num() != 32 || Y.Num() != 32)
		{
			return {};
		}
		Algorithm = { 0x30, 0x13, 0x06, 0x07, 0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x02, 0x01,
			0x06, 0x08, 0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x03, 0x01, 0x07 };
		Key.Add(0x04);
		Key.Append(X);
		Key.Append(Y);
	}
	else
	{
		return {};
	}
	TArray<uint8> BitString = { 0x00 };
	BitString.Append(Key);
	TArray<uint8> Body = Algorithm;
	Body.Append(DerTlv(0x03, BitString));
	return DerTlv(0x30, Body);
}
}

namespace McpRemoteCrypto
{
bool RandomBytes(TArray<uint8>& Out, int32 Count)
{
	Out.SetNumZeroed(Count);
#if WITH_SSL
	return Count > 0 && RAND_bytes(Out.GetData(), Count) == 1;
#else
	return false;
#endif
}

FString NewSecret(const TCHAR* Prefix, int32 Bytes)
{
	TArray<uint8> Raw;
	return RandomBytes(Raw, Bytes) ? FString(Prefix) + Base64UrlEncode(Raw.GetData(), Raw.Num()) : FString();
}

TArray<uint8> Sha256(const uint8* Data, int32 Length)
{
	TArray<uint8> Digest;
#if WITH_SSL
	Digest.SetNumZeroed(32);
	unsigned int Size = 0;
	if (EVP_Digest(Data, static_cast<size_t>(Length), Digest.GetData(), &Size, EVP_sha256(), nullptr) != 1 || Size != 32)
	{
		Digest.Reset();
	}
#endif
	return Digest;
}

FString HashOf(const FString& Text)
{
	FString Hash;
	return TryHashOf(Text, Hash) ? Hash : FString();
}

bool TryHashOf(const FString& Text, FString& OutHash)
{
	const FTCHARToUTF8 Utf8(*Text);
	const TArray<uint8> Digest = Sha256(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
	OutHash = Digest.Num() == 32 ? Base64UrlEncode(Digest.GetData(), Digest.Num()) : FString();
	return !OutHash.IsEmpty();
}

bool TryMacOf(const FString& Key, const FString& Text, FString& OutMac)
{
	OutMac.Reset();
#if WITH_SSL
	const FTCHARToUTF8 KeyUtf8(*Key);
	const FTCHARToUTF8 TextUtf8(*Text);
	uint8 Mac[EVP_MAX_MD_SIZE];
	unsigned int Size = 0;
	if (HMAC(EVP_sha256(), KeyUtf8.Get(), KeyUtf8.Length(), reinterpret_cast<const uint8*>(TextUtf8.Get()),
		static_cast<size_t>(TextUtf8.Length()), Mac, &Size) && Size == 32)
	{
		OutMac = Base64UrlEncode(Mac, 32);
	}
#endif
	return !OutMac.IsEmpty();
}

FString Base64UrlEncode(const uint8* Data, int32 Length)
{
	FString Out;
	Out.Reserve((Length * 4 + 2) / 3);
	for (int32 Index = 0; Index < Length; Index += 3)
	{
		const uint32 Chunk = (static_cast<uint32>(Data[Index]) << 16)
			| (Index + 1 < Length ? static_cast<uint32>(Data[Index + 1]) << 8 : 0u)
			| (Index + 2 < Length ? static_cast<uint32>(Data[Index + 2]) : 0u);
		const int32 Chars = FMath::Min(4, (Length - Index) * 4 / 3 + 1);
		for (int32 Shift = 0; Shift < Chars; ++Shift)
		{
			Out.AppendChar(static_cast<TCHAR>(Base64UrlAlphabet[(Chunk >> (18 - 6 * Shift)) & 0x3f]));
		}
	}
	return Out;
}

bool Base64UrlDecode(const FString& In, TArray<uint8>& Out)
{
	Out.Reset();
	uint32 Buffer = 0;
	int32 Bits = 0;
	for (const TCHAR Ch : In)
	{
		const ANSICHAR* Found = Ch < 128 ? FCStringAnsi::Strchr(Base64UrlAlphabet, static_cast<ANSICHAR>(Ch)) : nullptr;
		if (!Found || Ch == 0)
		{
			return false;
		}
		Buffer = (Buffer << 6) | static_cast<uint32>(Found - Base64UrlAlphabet);
		Bits += 6;
		if (Bits >= 8)
		{
			Bits -= 8;
			Out.Add(static_cast<uint8>((Buffer >> Bits) & 0xff));
		}
	}
	// Leftover bits must be zero and fewer than six: anything else is not a canonical encoding.
	return Bits < 6 && (Buffer & ((1u << Bits) - 1)) == 0;
}

bool VerifyWithJwk(const FJsonObject& Jwk, const FString& Alg, const FString& SigningInput, const TArray<uint8>& Signature)
{
#if WITH_SSL
	const TArray<uint8> Spki = SpkiOf(Jwk, Alg);
	TArray<uint8> Sig = Signature;
	if (Alg.Equals(TEXT("ES256"), ESearchCase::CaseSensitive))
	{
		// JWS carries r||s raw (RFC 7518 3.4); OpenSSL verifies the DER ECDSA-Sig-Value.
		if (Signature.Num() != 64)
		{
			return false;
		}
		TArray<uint8> Ints = DerUnsigned(Signature.GetData(), 32);
		Ints.Append(DerUnsigned(Signature.GetData() + 32, 32));
		Sig = DerTlv(0x30, Ints);
	}
	if (Spki.Num() == 0 || Sig.Num() == 0)
	{
		return false;
	}
	const unsigned char* Cursor = Spki.GetData();
	EVP_PKEY* Key = d2i_PUBKEY(nullptr, &Cursor, Spki.Num());
	EVP_MD_CTX* Context = EVP_MD_CTX_new();
	const FTCHARToUTF8 Input(*SigningInput);
	const bool bValid = Key && Context && (Alg != TEXT("RS256") || EVP_PKEY_bits(Key) >= 2048)
		&& EVP_DigestVerifyInit(Context, nullptr, EVP_sha256(), nullptr, Key) == 1
		&& EVP_DigestVerifyUpdate(Context, Input.Get(), static_cast<size_t>(Input.Length())) == 1
		&& EVP_DigestVerifyFinal(Context, Sig.GetData(), static_cast<size_t>(Sig.Num())) == 1;
	EVP_MD_CTX_free(Context);
	EVP_PKEY_free(Key);
	return bValid;
#else
	return false;
#endif
}
}
