#pragma once

#include "CoreMinimal.h"
#include "Misc/DateTime.h"

struct ssl_ctx_st;

/** This project's tunnel on an OpenTunnel server: its id and hostname, the token that attaches it, and the certificate
 *  for its hostname with the key that never leaves this machine. Kept in Saved/MCP/tunnel/<server host>/. */
struct FMcpTunnelIdentity
{
	FString Id;
	FString Hostname;
	FString Token;
	FString PrivateKeyPem;
	FString CsrPem;
	FString CertificatePem;
	FString ChainPem;
	/** When the certificate's leaf expires, read from the leaf itself. */
	FDateTime CertificateExpiry;
	/** The route this editor claims: a random DNS label, so its address <Route>.<Hostname> is covered by the tunnel's
	 *  wildcard certificate but named in no certificate log. */
	FString Route;

	bool HasCertificate() const { return !CertificatePem.IsEmpty() && !PrivateKeyPem.IsEmpty(); }
	/** Whether its certificate's leaf has expired at Now: no visitor's TLS handshake succeeds with it then. */
	bool HasExpired(const FDateTime& Now) const { return CertificateExpiry <= Now; }
};

// OpenTunnel's provisioning (docs/protocol.md): a tunnel from the server, a P-256 key and CSR made here, the server's
// ACME certificate for <id>.<domain> and *.<id>.<domain> waited for, and renewals picked up as the server makes them.
namespace McpTunnelIdentity
{
	/** The identity saved for the server Api (https://host), provisioned when there is none or it was left half-way.
	 *  InOut keeps a tunnel the server allocated whose files could not all be saved, so the next call saves it again
	 *  instead of allocating another; reset it when the tunnel is given up. ShouldStop is asked between steps (a
	 *  provision waits up to a few minutes for the certificate). */
	bool LoadOrProvision(const FString& Api, FMcpTunnelIdentity& InOut, FString& OutError, TFunctionRef<bool()> ShouldStop);

	/** Asks the server for the current certificate. One that McpTunnelKeys::ShouldTake accepts goes into Identity, and
	 *  the saved copy is brought up to date with Identity's (also after a save that failed before). False when the
	 *  server could not be asked; OutState is the state it reported otherwise. Nothing changes once ShouldStop says so. */
	bool RefreshCertificate(const FString& Api, FMcpTunnelIdentity& Identity, FString& OutState, TFunctionRef<bool()> ShouldStop);

	/** Whether the server allocated this tunnel: an id fit for an API path, a hostname and a token. */
	bool IsAllocated(const FMcpTunnelIdentity& Identity);

	/** A tunnel id as an API path may carry it: 1-63 ASCII letters, digits, '-' and '_'. */
	bool IsTunnelId(const FString& Id);

	/** Drops the saved identity, so the next start provisions a new tunnel (the server no longer knows this one). */
	void Forget(const FString& Api);
}

// The tunnel's files in Saved/MCP/tunnel/<server host>/: tunnel.json (id and hostname), token, private-key.pem and route
// (readable by this account only), csr.pem, and certificate.json (the certificate with its chain, saved as one file).
namespace McpTunnelStore
{
	FString Directory(const FString& Api);

	/** Whether Root (Saved/MCP/tunnel) holds a tunnel a server allocated: a folder with its tunnel.json, saved last. */
	bool HoldsTunnel(const FString& Root);

	/** What Directory holds; fields stay empty for what is missing. The expiry is read from the certificate. */
	FMcpTunnelIdentity Load(const FString& Directory);

	/** Saves an allocated tunnel before its key is bound: token, key and CSR first, tunnel.json last. */
	bool SavePending(const FString& Directory, const FMcpTunnelIdentity& Identity);

	/** Saves the certificate and chain in one file; true without writing when the saved one is the same. */
	bool SaveCertificate(const FString& Directory, const FMcpTunnelIdentity& Identity);

	/** Reads the saved route into Identity, or makes and saves a new one. */
	bool EnsureRoute(const FString& Directory, FMcpTunnelIdentity& Identity);

	/** tunnel.json and certificate.json as text, and read back into Out (false when the text is not such a file). */
	FString MetadataJson(const FMcpTunnelIdentity& Identity);
	bool ReadMetadata(const FString& Text, FMcpTunnelIdentity& Out);
	FString CertificateJson(const FMcpTunnelIdentity& Identity);
	bool ReadCertificate(const FString& Text, FMcpTunnelIdentity& Out);

#if WITH_DEV_AUTOMATION_TESTS
	/** While it lives, every tunnel is kept in a test's folder Root instead of Saved/MCP/tunnel, on every thread. */
	class FTestRootScope
	{
	public:
		explicit FTestRootScope(const FString& Root);
		~FTestRootScope();
		UE_NONCOPYABLE(FTestRootScope);
	};
#endif
}

// The OpenSSL side: the key and CSR, and the TLS server context the tunnel's connections are answered with.
namespace McpTunnelKeys
{
	/** A new P-256 key (PKCS#8 PEM) and a CSR for Hostname and *.Hostname signed with it (ECDSA SHA-256). */
	bool MakeKeyAndCsr(const FString& Hostname, FString& OutKeyPem, FString& OutCsrPem);

	/** When the first certificate in Pem expires (its notAfter); false when it does not parse. */
	bool CertificateExpiry(const FString& Pem, FDateTime& OutExpiry);

	/** A TLS 1.2+ server context with the identity's certificate, chain and key, offering http/1.1; null on failure,
	 *  also when a certificate of the chain does not parse. */
	ssl_ctx_st* MakeServerContext(const FMcpTunnelIdentity& Identity, FString& OutError);
	void FreeServerContext(ssl_ctx_st* Context);

	/** Whether a certificate the server reports ready replaces Current's: it differs, its leaf has not expired at Now,
	 *  and it loads with the key, chain included. */
	bool ShouldTake(const FMcpTunnelIdentity& Candidate, const FMcpTunnelIdentity& Current, const FDateTime& Now);
}
