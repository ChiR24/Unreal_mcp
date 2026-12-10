// The tunnel's OpenSSL work: a P-256 key with its certificate request, and the TLS server context that answers the
// public connections the bridge carries (TLS ends here, in the editor: the relay only ever sees encrypted bytes).
#include "MCP/RemoteAccess/Tunnel/McpTunnelIdentity.h"

#if WITH_SSL
#define UI OSSL_UI
#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#endif
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/ssl.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>
#undef UI
#if PLATFORM_WINDOWS
#include "Windows/HideWindowsPlatformTypes.h"
#endif

namespace
{
FString TunnelBioText(BIO* Bio)
{
	char* Data = nullptr;
	const long Length = BIO_get_mem_data(Bio, &Data);
	const FUTF8ToTCHAR Text(Data, static_cast<int32>(FMath::Max(Length, 0L)));
	return FString(Text.Length(), Text.Get());
}

BIO* TunnelTextBio(const FString& Text)
{
	const FTCHARToUTF8 Utf8(*Text);
	BIO* Bio = BIO_new(BIO_s_mem());
	if (Bio && BIO_write(Bio, Utf8.Get(), Utf8.Length()) != Utf8.Length())
	{
		BIO_free(Bio);
		return nullptr;
	}
	return Bio;
}

// The editor speaks HTTP/1.1 only: it is chosen when the client offers it, otherwise no protocol is (and the client
// falls back to HTTP/1.1, as without ALPN).
int SelectHttp11(SSL*, const unsigned char** Out, unsigned char* OutLength, const unsigned char* In, unsigned int InLength, void*)
{
	for (unsigned int At = 0; At < InLength; At += 1u + In[At])
	{
		if (In[At] == 8 && At + 9 <= InLength && FMemory::Memcmp(In + At + 1, "http/1.1", 8) == 0)
		{
			*Out = In + At + 1;
			*OutLength = 8;
			return SSL_TLSEXT_ERR_OK;
		}
	}
	return SSL_TLSEXT_ERR_NOACK;
}
}

namespace McpTunnelKeys
{
bool MakeKeyAndCsr(const FString& Hostname, FString& OutKeyPem, FString& OutCsrPem)
{
	EVP_PKEY* Key = nullptr;
	EVP_PKEY_CTX* KeyContext = EVP_PKEY_CTX_new_id(EVP_PKEY_EC, nullptr);
	bool bMade = KeyContext && EVP_PKEY_keygen_init(KeyContext) == 1
		&& EVP_PKEY_CTX_set_ec_paramgen_curve_nid(KeyContext, NID_X9_62_prime256v1) == 1 && EVP_PKEY_keygen(KeyContext, &Key) == 1;
	EVP_PKEY_CTX_free(KeyContext);
	X509_REQ* Request = bMade ? X509_REQ_new() : nullptr;
	X509_NAME* Subject = Request ? X509_REQ_get_subject_name(Request) : nullptr;
	const FTCHARToUTF8 Host(*Hostname.ToLower());
	const FTCHARToUTF8 AltNames(*FString::Printf(TEXT("DNS:%s,DNS:*.%s"), *Hostname.ToLower(), *Hostname.ToLower()));
	bMade = Subject && X509_REQ_set_version(Request, 0) == 1
		&& X509_NAME_add_entry_by_txt(Subject, "CN", MBSTRING_UTF8, reinterpret_cast<const unsigned char*>(Host.Get()), -1, -1, 0) == 1
		&& X509_REQ_set_pubkey(Request, Key) == 1;
	X509V3_CTX ExtensionContext;
	X509V3_set_ctx_nodb(&ExtensionContext);
	X509V3_set_ctx(&ExtensionContext, nullptr, nullptr, Request, nullptr, 0);
	STACK_OF(X509_EXTENSION)* Extensions = bMade ? sk_X509_EXTENSION_new_null() : nullptr;
	X509_EXTENSION* AltName = Extensions ? X509V3_EXT_conf_nid(nullptr, &ExtensionContext, NID_subject_alt_name,
		const_cast<char*>(AltNames.Get())) : nullptr;
	if (AltName && sk_X509_EXTENSION_push(Extensions, AltName) <= 0)
	{
		X509_EXTENSION_free(AltName);
		AltName = nullptr;
	}
	bMade = AltName && X509_REQ_add_extensions(Request, Extensions) == 1 && X509_REQ_sign(Request, Key, EVP_sha256()) > 0;
	sk_X509_EXTENSION_pop_free(Extensions, X509_EXTENSION_free);
	BIO* KeyBio = BIO_new(BIO_s_mem());
	BIO* CsrBio = BIO_new(BIO_s_mem());
	bMade = bMade && KeyBio && CsrBio && PEM_write_bio_PrivateKey(KeyBio, Key, nullptr, nullptr, 0, nullptr, nullptr) == 1
		&& PEM_write_bio_X509_REQ(CsrBio, Request) == 1;
	if (bMade)
	{
		OutKeyPem = TunnelBioText(KeyBio);
		OutCsrPem = TunnelBioText(CsrBio);
	}
	BIO_free(KeyBio);
	BIO_free(CsrBio);
	X509_REQ_free(Request);
	EVP_PKEY_free(Key);
	ERR_clear_error();
	return bMade;
}

bool CertificateExpiry(const FString& Pem, FDateTime& OutExpiry)
{
	BIO* Bio = TunnelTextBio(Pem);
	X509* Certificate = Bio ? PEM_read_bio_X509(Bio, nullptr, nullptr, nullptr) : nullptr;
	const ASN1_TIME* NotAfter = Certificate ? X509_get0_notAfter(Certificate) : nullptr;
	struct tm Time = {};
	const bool bRead = NotAfter && ASN1_TIME_to_tm(NotAfter, &Time) == 1
		&& FDateTime::Validate(Time.tm_year + 1900, Time.tm_mon + 1, Time.tm_mday, Time.tm_hour, Time.tm_min, Time.tm_sec, 0);
	if (bRead)
	{
		OutExpiry = FDateTime(Time.tm_year + 1900, Time.tm_mon + 1, Time.tm_mday, Time.tm_hour, Time.tm_min, Time.tm_sec);
	}
	X509_free(Certificate);
	BIO_free(Bio);
	ERR_clear_error();
	return bRead;
}

ssl_ctx_st* MakeServerContext(const FMcpTunnelIdentity& Identity, FString& OutError)
{
	SSL_CTX* Context = SSL_CTX_new(TLS_server_method());
	BIO* CertificateBio = TunnelTextBio(Identity.CertificatePem + TEXT("\n") + Identity.ChainPem);
	BIO* KeyBio = TunnelTextBio(Identity.PrivateKeyPem);
	X509* Leaf = CertificateBio ? PEM_read_bio_X509(CertificateBio, nullptr, nullptr, nullptr) : nullptr;
	EVP_PKEY* Key = KeyBio ? PEM_read_bio_PrivateKey(KeyBio, nullptr, nullptr, nullptr) : nullptr;
	bool bLoaded = Context && Leaf && Key && SSL_CTX_set_min_proto_version(Context, TLS1_2_VERSION) == 1
		&& SSL_CTX_use_certificate(Context, Leaf) == 1 && SSL_CTX_use_PrivateKey(Context, Key) == 1
		&& SSL_CTX_check_private_key(Context) == 1;
	ERR_clear_error();
	for (X509* Issuer = bLoaded ? PEM_read_bio_X509(CertificateBio, nullptr, nullptr, nullptr) : nullptr; Issuer;
		Issuer = PEM_read_bio_X509(CertificateBio, nullptr, nullptr, nullptr))
	{
		if (SSL_CTX_add0_chain_cert(Context, Issuer) != 1)
		{
			X509_free(Issuer);
			bLoaded = false;
			break;
		}
	}
	// The chain ends where no further certificate starts ("no start line"); any other error is a certificate that
	// starts and does not parse, and a chain without it would not verify (SSL_CTX_use_certificate_chain_file's rule).
	const unsigned long LastError = ERR_peek_last_error();
	bLoaded = bLoaded && ERR_GET_LIB(LastError) == ERR_LIB_PEM && ERR_GET_REASON(LastError) == PEM_R_NO_START_LINE;
	X509_free(Leaf);
	EVP_PKEY_free(Key);
	BIO_free(CertificateBio);
	BIO_free(KeyBio);
	ERR_clear_error();
	if (!bLoaded)
	{
		SSL_CTX_free(Context);
		OutError = TEXT("the tunnel's certificate, its chain or its key does not load");
		return nullptr;
	}
	SSL_CTX_set_alpn_select_cb(Context, &SelectHttp11, nullptr);
	return Context;
}

void FreeServerContext(ssl_ctx_st* Context)
{
	SSL_CTX_free(Context);
}
}
#else
namespace McpTunnelKeys
{
bool MakeKeyAndCsr(const FString&, FString&, FString&) { return false; }
bool CertificateExpiry(const FString&, FDateTime&) { return false; }
ssl_ctx_st* MakeServerContext(const FMcpTunnelIdentity&, FString& OutError)
{
	OutError = TEXT("this editor was built without TLS");
	return nullptr;
}
void FreeServerContext(ssl_ctx_st*) {}
}
#endif

namespace McpTunnelKeys
{
bool ShouldTake(const FMcpTunnelIdentity& Candidate, const FMcpTunnelIdentity& Current, const FDateTime& Now)
{
	FDateTime Expiry;
	if ((Candidate.CertificatePem == Current.CertificatePem && Candidate.ChainPem == Current.ChainPem)
		|| !CertificateExpiry(Candidate.CertificatePem, Expiry) || Expiry <= Now)
	{
		return false;
	}
	FString Error;
	ssl_ctx_st* Context = MakeServerContext(Candidate, Error);
	const bool bLoads = Context != nullptr;
	FreeServerContext(Context);
	return bLoads;
}
}
