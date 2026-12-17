#pragma once

#include "CoreMinimal.h"

#include "McpCapabilityScopes.h"

class UEngineWireSettings;

// A resolved, non-secret security principal. Identity is safe to log/echo
// ("loopback", "legacy", or "scoped:<normalized-profile>"); the presented token
// is never stored here. The plugin is the sole authority: this principal is bound
// to a WebSocket socket or a native /mcp session and re-consulted on every request.
struct FMcpCapabilityPrincipal
{
	FString Identity;
	TArray<EMcpCapabilityScope> Scopes;
	TArray<FString> AllowedPathPrefixes;
	TArray<FString> AllowedProjects;
	int32 MaxRequestsPerMinute = 0;
	int32 MaxToolCallsPerMinute = 0;
	// McpCapabilityPrincipal::AuthorityRevision() when Resolve made this; a holder compares it to see staleness.
	uint32 AuthorityRevision = 0;
	bool bAuthenticated = false;
	bool bDeprecated = false;
	// Signed in from outside this machine, through the remote access door (an OAuth app, or a scoped token sent there).
	// Such a caller never runs code on this computer: no Python, no C++ class written, compiled or removed, no build
	// (UBT, UAT) and no Live Coding or Module console command.
	bool bRemote = false;
	// Which session of its app calls, by its own word (McpClientLabel): it tells callers of one token apart in what a
	// reply says, never in what one may do. Empty when the app gave none.
	FString Client;

	// Exact-set membership with an Admin wildcard. NOT rank-based: holding Write
	// never implies Read or Destructive. An empty scope set authorizes nothing.
	bool IsScopeAuthorized(EMcpCapabilityScope Required) const;

	bool IsPathRestricted() const { return AllowedPathPrefixes.Num() > 0; }
	bool IsProjectRestricted() const { return AllowedProjects.Num() > 0; }
};

// Inputs for one principal resolution, grouped so the resolver stays within the
// argument budget and the presented token is passed by const-ref, never copied.
struct FMcpPrincipalResolveRequest
{
	FString PresentedToken;
	bool bIsLoopback = false;
	bool bRequireToken = false;
};

namespace McpCapabilityPrincipal
{
	// Resolve the principal for a presented token. Every candidate (each valid
	// scoped token, then the legacy token) is compared in constant time with no
	// early break, so timing never reveals which token matched. A scoped token that
	// collides with the legacy token wins (narrower). No-token loopback binds admin;
	// a required-but-unmatched token yields an unauthenticated principal.
	FMcpCapabilityPrincipal Resolve(
		const FMcpPrincipalResolveRequest& Request,
		const UEngineWireSettings& Settings);

	// Lower-case wire name for a scope, used in authority descriptors and errors.
	FString ScopeToString(EMcpCapabilityScope Scope);

	// Moves whenever the token candidates are rebuilt: a settings edit, or a token file replaced on disk. A principal
	// a connection resolved under an older revision may carry authority its token no longer has. Reads the token file
	// on every call, so a request is judged by the file as it is now.
	uint32 AuthorityRevision(const UEngineWireSettings& Settings);

	// The same revision for a path too hot to read the token file each time: the live log asks once per line. A
	// settings edit or another settings object is seen at once, as by AuthorityRevision; the token file is looked at by
	// a stat and read only when it changed since the last read, or changed too close to it to tell (FMcpAuthorityTable::
	// StatRevision). So a token file written over, renamed over or removed is seen by the next call, with no window, and
	// a principal resolved under the old token is stale from then on.
	uint32 StatAuthorityRevision(const UEngineWireSettings& Settings);

	// The principal of the request whose handler runs on the game thread now; null between requests, off the game
	// thread, and for a request the gate never saw. ProcessAutomationRequest sets it around each dispatch.
	ENGINEWIRE_API const FMcpCapabilityPrincipal* ActiveRequestPrincipal();

	// Makes Principal the active one until destroyed; the previous one comes back, so in-process steps nest. A handler that
	// goes on from a ticker keeps a copy of its caller and opens one there: a ticker runs with none, and none permits all.
	struct ENGINEWIRE_API FActiveRequestScope
	{
		explicit FActiveRequestScope(const FMcpCapabilityPrincipal* Principal);
		~FActiveRequestScope();
		const FMcpCapabilityPrincipal* Previous;
	};

	// False when the active principal is path-restricted and PackageName lies under none of its prefixes. The gate
	// checks the paths a request names; a handler can still reach others (a default folder, a label, a reference,
	// a dependent asset), so the shared save, delete and property-walk sinks ask this before they act.
	ENGINEWIRE_API bool ActiveRequestPermitsPath(const FString& PackageName);

	// Whether PackageName lies under one of Prefixes, outside any request: the rule ActiveRequestPermitsPath applies to
	// the active principal's prefixes (an empty list permits nothing).
	ENGINEWIRE_API bool PathWithinAny(const TArray<FString>& Prefixes, const FString& PackageName);

	// One key for a set of prefixes, whatever order a caller's grant lists them in: what is counted per reach (live state
	// revisions, the change journal's cursor) is kept by it, so callers held to the same paths share one count.
	ENGINEWIRE_API FString PrefixSetKey(const TArray<FString>& Prefixes);

	// The same for an object: an actor, or a component of one, counts as its level's map package (a World Partition
	// actor's own package is under /Game/__ExternalActors__); anything else as its outermost package. True for null.
	ENGINEWIRE_API bool ActiveRequestPermitsObject(const UObject* Object);

	// The package ActiveRequestPermitsObject judges Object by (a Play copy's map as the map it was made from), for a
	// record that names the object after it is gone. Empty for null.
	ENGINEWIRE_API FString PackageCountedFor(const UObject* Object);

	// What a request may resolve a name or relative path to: content inside the active principal's prefixes, or the
	// engine's own (a native /Script type, /Engine content, an engine plugin's), which belongs to no prefix. The shared
	// resolvers (path rooting, a class, Blueprint, struct or enum by name, an asset load) pass over the rest as absent.
	ENGINEWIRE_API bool ActiveRequestPermitsReference(const FString& PackageName);

	// The same for a found object (a class, a struct, an asset): its outermost package. True for null.
	ENGINEWIRE_API bool ActiveRequestPermitsReferenceTo(const UObject* Object);

	// Whether the active principal is held to path prefixes. Project files outside content (a Config ini) lie under
	// none of them, so a handler that rewrites one refuses such a caller.
	ENGINEWIRE_API bool ActiveRequestIsPathRestricted();

	// The active principal's path prefixes as configured (empty when it is held to none, or none is active): for a
	// handler in another module that judges the caller's own content when the call names no path. A copy.
	ENGINEWIRE_API TArray<FString> ActiveRequestPathPrefixes();

	// Whether the active principal came in from outside this machine (bRemote).
	ENGINEWIRE_API bool ActiveRequestIsRemote();

	// Whether the active principal holds Scope (true with none active). For an action that does more than its
	// record's scope only in some calls, inside a folded family where policy.raisedBy would raise every sibling too.
	bool ActiveRequestHoldsScope(EMcpCapabilityScope Scope);

	// Whose a call is: the principal's identity, marked with the remote door for an app signed in from outside, so a
	// scoped token sent through both doors is two callers (tasks, result pages, a Play a call started).
	inline FString CallOwner(const FMcpCapabilityPrincipal& Principal)
	{
		return Principal.bRemote ? TEXT("remote:") + Principal.Identity : Principal.Identity;
	}
}
