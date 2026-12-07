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
	FDateTime CertificateExpiry;
	/** The route this editor claims: a random DNS label, so its address <Route>.<Hostname> is covered by the tunnel's
	 *  wildcard certificate but named in no certificate log. */
	FString Route;

	bool HasCertificate() const { return !CertificatePem.IsEmpty() && !PrivateKeyPem.IsEmpty(); }
};

// OpenTunnel's provisioning (docs/protocol.md): a tunnel from the server, a P-256 key and CSR made here, the server's
// ACME certificate for <id>.<domain> and *.<id>.<domain> waited for, and renewals picked up as the server makes them.
namespace McpTunnelIdentity
{
	/** The identity saved for the server Api (https://host), provisioned when there is none or it was left half-way.
	 *  ShouldStop is asked between steps (a provision waits up to a few minutes for the certificate). */
	bool LoadOrProvision(const FString& Api, FMcpTunnelIdentity& Out, FString& OutError, TFunctionRef<bool()> ShouldStop);

	/** Asks the server for the current certificate and saves a newer one into Identity; false only when the server
	 *  could not be asked. */
	bool RefreshCertificate(const FString& Api, FMcpTunnelIdentity& Identity, TFunctionRef<bool()> ShouldStop);

	/** Drops the saved identity, so the next start provisions a new tunnel (the server no longer knows this one). */
	void Forget(const FString& Api);
}

// The OpenSSL side: the key and CSR, and the TLS server context the tunnel's connections are answered with.
namespace McpTunnelKeys
{
	/** A new P-256 key (PKCS#8 PEM) and a CSR for Hostname and *.Hostname signed with it (ECDSA SHA-256). */
	bool MakeKeyAndCsr(const FString& Hostname, FString& OutKeyPem, FString& OutCsrPem);

	/** A TLS 1.2+ server context with the identity's certificate, chain and key, offering http/1.1; null on failure. */
	ssl_ctx_st* MakeServerContext(const FMcpTunnelIdentity& Identity, FString& OutError);
	void FreeServerContext(ssl_ctx_st* Context);
}
