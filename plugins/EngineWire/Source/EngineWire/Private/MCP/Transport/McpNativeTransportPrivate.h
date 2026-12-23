#pragma once

#include "MCP/Transport/McpNativeTransport.h"
#include "MCP/Protocol/McpJsonRpc.h"
// McpCanonicalizeRequestId keys an in-flight call by its JSON-RPC id; "str:"/"num:"
// namespacing keeps a string "1" and a numeric 1 from cross-cancelling.
#include "MCP/Execute/McpNativeReceiptEnrichment.h"
#include "MCP/Execute/McpNativeGatewayReceipt.h"
#include "Foundation/McpSecureTokenCompare.h"
#include "MCP/Registry/McpToolRegistry.h"
#include "MCP/Registry/McpToolDefinition.h"
#include "EngineWireSubsystem.h"
#include "EngineWireSettings.h"
#include "Misc/Guid.h"
#include "Sockets.h"
#include "SocketSubsystem.h"
#include "IPAddress.h"
#include "Async/Async.h"
#include "HAL/PlatformProcess.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

DECLARE_LOG_CATEGORY_EXTERN(LogMcpNativeTransport, Log, All);


// Native MCP protocol-version set.
//
// Intentional legacy asymmetry: the native C++ transport deliberately supports
// ONLY the three modern protocol versions (2025-11-25, 2025-06-18, 2025-03-26).
// The TypeScript SDK's negotiation table additionally carries OLDER legacy
// versions for backward compatibility with long-lived client installs; the
// native surface does NOT, because every native client negotiates fresh at
// initialize and we refuse to maintain compatibility shims for protocol
// versions the supported engine targets never shipped against. Do NOT add
// unsupported (future or legacy) versions here — the latest three are the
// supported set.
inline const TArray<FString>& McpSupportedProtocolVersions()
{
    static const TArray<FString> Versions =
    {
        TEXT("2025-11-25"),
        TEXT("2025-06-18"),
        TEXT("2025-03-26")
    };
    return Versions;
}

// Latest supported version; the server negotiates down to this for unknown request versions.
inline const FString& McpLatestProtocolVersion()
{
    static const FString Version(TEXT("2025-11-25"));
    return Version;
}

// What a request on a session that is gone (expired, closed, never opened) is told.
inline const TCHAR* const McpSessionExpiredMessage = TEXT("Invalid or expired session ID");

inline bool McpIsSupportedProtocolVersion(const FString& Version)
{
    return McpSupportedProtocolVersions().Contains(Version);
}

// The rate-limit key of an app signed in from outside: its principal alone. Every remote request arrives from the
// tunnel on 127.0.0.1, and what an app says about itself (clientInfo) is its own to change, so neither may give it a
// fresh budget; all of its sessions, implicit ones included, share this one.
inline FString McpRemoteClientRateKey(const FMcpCapabilityPrincipal& Principal)
{
    return TEXT("remote:") + Principal.Identity;
}

// Which session of its app sent the request: the label it gave (a short plain word, since other callers read it), else a
// piece of its session id's hash (the id itself is the session's key), else nothing.
FString McpClientLabel(const FParsedHttpRequest& Request);

/** A notification as a listen stream carries it: the listen request's id, verbatim, in params._meta (none for a GET
 *  stream's). */
FString McpStreamNotification(const TCHAR* Method, const TSharedPtr<FJsonObject>& Params, const TSharedPtr<FJsonValue>& ListenId);

// Whose a call's task, idempotency slot and result pages are: the principal's identity, marked with the remote door for
// an app signed in from outside. A scoped token sent through both doors is two callers, so neither lists, reads, cancels
// or replays what the other started. A local caller's key is its identity, as before.
inline FString McpNativeCallOwner(const FMcpCapabilityPrincipal& Principal)
{
    return McpCapabilityPrincipal::CallOwner(Principal);
}

// What McpNativeCallOwner puts before the identity of an app signed in from outside: a call owner starting with it is one.
inline FString McpRemoteCallOwnerMark()
{
    FMcpCapabilityPrincipal Remote;
    Remote.bRemote = true;
    return McpNativeCallOwner(Remote);
}

// The principal the request this thread serves was resolved to, and the session it was checked against. While it is
// in place, FMcpNativeTransport::GetSessionPrincipal answers with it for that session, so the request is authorized and
// dispatched as itself, never as what a concurrent request on the same session stored. Scopes nest: the previous one
// comes back (McpNativeTransportSessionPrincipals.cpp).
struct FMcpNativeRequestScope
{
    FMcpNativeRequestScope(const FMcpCapabilityPrincipal& InPrincipal, const FString& InSessionId);
    ~FMcpNativeRequestScope();
    FMcpNativeRequestScope(const FMcpNativeRequestScope&) = delete;
    FMcpNativeRequestScope& operator=(const FMcpNativeRequestScope&) = delete;

    const FMcpCapabilityPrincipal& Principal;
    const FString SessionId;
    FMcpNativeRequestScope* const Previous;
    // The principal of the innermost scope for SessionId on this thread; null when there is none.
    static const FMcpCapabilityPrincipal* Find(const FString& SessionId);
};

// The reply to a call answered here (manage_tools), without the editor's queue: Result with its own verdict.
FString McpLocalToolReply(const TSharedPtr<FJsonValue>& Id, const TSharedPtr<FJsonObject>& Result);

// The receipt context of the call a pending connection carries: its caller, its join keys and timing, the gateway's
// warnings and provenance, who may page its result and how it is aggregated.
inline FMcpReceiptContext McpReceiptContextOf(const FSSEConnection& Conn)
{
    FMcpReceiptContext Context;
    Context.Caller = Conn.Principal;
    Context.Client = Conn.Client;
    Context.CallerPathPrefixes = Conn.CallerPathPrefixes;
    Context.CorrelationId = Conn.CorrelationId;
    Context.RequestId = Conn.RequestId;
    Context.IdempotencyId = Conn.IdempotencyId;
    Context.StartTimeSeconds = Conn.RequestStartSeconds;
    Context.GatewayWarnings = Conn.GatewayWarnings;
    Context.Provenance = Conn.Provenance;
    Context.PageOwner = Conn.PageOwner;
    Context.Aggregate = Conn.Aggregate;
    Context.Shape = Conn.Shape;
    Context.Params = Conn.Params;
    return Context;
}
