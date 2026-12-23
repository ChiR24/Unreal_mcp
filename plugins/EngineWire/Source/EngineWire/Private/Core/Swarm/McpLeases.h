// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

struct FMcpCapabilityPrincipal;

// Leases for agents sharing one editor (system_control lease): a caller holds a folder, an asset or a level actor for a
// while, and the pre-queue gate refuses another caller's write that names it (LEASE_HELD) before anything is queued.
// What a write names is read from its payload as the path gate reads it (every /Game path, a folder covering what is
// under it) and from its actor fields (actorName, actorNames, actors[].actorName, toActor). A lease ends when its holder
// releases it or its time runs out; reads are never refused. Thread-safe: the gate runs on the transports' threads.
namespace McpLeases
{
struct FLease
{
	FString Id;
	FString Holder;
	/** Folders and assets (/Game/...), and actors as actor:<label or name>. */
	TArray<FString> Targets;
	FString Note;
	double ExpiresAt = 0.0;
};

/** What a write payload names: its paths (package or folder) and its actors. */
struct FNamed
{
	TArray<FString> Paths;
	TArray<FString> Actors;
};
FNamed NamedBy(const TSharedPtr<FJsonObject>& Payload);

/** Takes Targets for Holder for Seconds; false with the leases of others in the way (nothing taken then). Holder's own
 *  earlier leases on the same targets are renewed in place. */
bool Acquire(const FString& Holder, const TArray<FString>& Targets, double Seconds, const FString& Note, FLease& Out, TArray<FLease>& OutConflicts);
/** Ends Holder's lease Id (all of Holder's when Id is empty); the number ended. */
int32 Release(const FString& Holder, const FString& Id);
/** Every lease in force. */
TArray<FLease> List();
/** The lease of someone other than Holder that a write naming Named runs into, if any. */
bool Blocking(const FString& Holder, const FNamed& Named, FLease& Out);
/** Why a write by Caller with Payload is refused (another caller's lease covers what it names), else empty. A caller
 *  held to paths is told the lease's id and time left, not whose it is, its note or its targets. */
FString Refusal(const FMcpCapabilityPrincipal& Caller, const TSharedPtr<FJsonObject>& Payload);
/** Whether Target (a lease target) covers a path or actor a write names. */
bool Covers(const FString& Target, const FString& Named);

TSharedPtr<FJsonObject> ToJson(const FLease& Lease);
/** ToJson as Viewer is shown a lease. A caller held to paths sees its own leases whole, and another caller's only by
 *  the targets inside its paths or a folder above them, with no holder or note; null when no target is left, so it
 *  learns nothing of a lease that lies wholly outside its paths, not even that there is one. */
TSharedPtr<FJsonObject> ToJsonFor(const FLease& Lease, const FMcpCapabilityPrincipal& Viewer);
/** The leases Viewer is shown (ToJsonFor), the rest left out without a count. */
TArray<TSharedPtr<FJsonValue>> ShownTo(const TArray<FLease>& Leases, const FMcpCapabilityPrincipal& Viewer);
} // namespace McpLeases
