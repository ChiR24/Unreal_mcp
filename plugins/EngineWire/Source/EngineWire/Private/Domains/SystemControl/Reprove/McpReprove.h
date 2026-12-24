// Copyright (c) 2025 EngineWire Contributors

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

class FMcpBridgeWebSocket;
class UEngineWireSubsystem;
struct FMcpCapabilityPrincipal;

// system_control reprove: the audits a caller ran, run again only where a change since their last run touched what
// they read, each answered with the findings that are new and the ones that went. What an audit reads is its
// footprint: the level's actors (of some classes), what those actors draw with, assets of some classes under a folder,
// the one asset it judges and all that asset uses, files beside the assets, or live state no change record carries. The
// changes are the change journal's (actors and packages, by whoever made them); a changed package reaches an audit
// through the asset registry's referencers, so a texture edit re-runs the audits of the materials and levels using it.
namespace McpReprove
{
struct FFootprint
{
	const TCHAR* Action = nullptr;
	/** Reads the open level's actors: these classes and their children, any when empty. */
	bool bActors = false;
	TArray<FString> ActorClasses;
	/** Reads what the level's actors draw and play with (their meshes, materials, textures, sounds). */
	bool bLevelAssets = false;
	/** Reads assets of these classes ("Object": any) under the folders PathParams name (default /Game). */
	TArray<FString> AssetClasses;
	TArray<FString> PathParams;
	/** Params naming the one asset it judges, which is read with everything it uses. */
	TArray<FString> SubjectParams;
	/** Project-relative folders or files it reads beside the assets, fingerprinted by size and time. */
	TArray<FString> Files;
	/** Reads state no change record carries (settings held in memory, the last frame drawn): always run again. */
	bool bLive = false;
	FString LiveWhy;
};

/** The footprint of an audit action (audit_placement), or null for an action reprove does not know. */
const FFootprint* FindFootprint(const FString& Action);
/** Every known audit action. */
TArray<FString> KnownAudits();

struct FChange
{
	bool bActor = false;
	/** An actor's path, or a package's name. */
	FString Path;
	/** An actor's class path; empty when the actor is gone. */
	FString Class;
	/** Inside the caller's prefixes (always, for a caller held to none). */
	bool bWithin = true;
};

/** A package that is, or uses, a changed one: the change's place in FChangeSet::Changes. */
struct FUser
{
	FName Package;
	int32 Change = 0;
};

struct FChangeSet
{
	TArray<FChange> Changes;
	uint64 ToSeq = 0;
	/** The journal dropped changes after the cursor: every audit runs again. */
	bool bLost = false;
	/** The caller's prefixes (none: not held). A held caller's audits read only its own content, so only a change to
	 *  that content, or to what its content uses, runs one again: what other teams change of their own does not. */
	TArray<FString> Prefixes;
	/** A held caller's own packages the changes reach (FollowOwn). */
	TArray<FUser> OwnUsers;
};

/** What the journal kept after Seq, for a caller held to Prefixes (none: every caller's). */
void ChangesSince(uint64 Seq, FChangeSet& Out, const TArray<FString>& Prefixes);

/** Fills OwnUsers for a held caller's set: every package that uses a changed one, transitively, is followed to the end,
 *  and its own among them are kept. A walk cut at a limit would have to answer either that another team's change ran
 *  its audit again, which tells how widely that content is used, or that nothing it reads changed, which may be wrong.
 *  One walk serves every change, so a package is asked for its referencers once. */
void FollowOwn(FChangeSet& Set);

/** The packages that use a package, transitively (the asset registry's referencers), the package itself first; past
 *  Limit packages the walk stops, and bOverflow says the rest were not followed. For a caller held to no paths. */
struct FReached
{
	TArray<FName> Packages;
	bool bOverflow = false;
};

class FReach
{
public:
	explicit FReach(int32 InLimit = 4096) : Limit(InLimit) {}
	const FReached& Of(FName Package);
	int32 GetLimit() const { return Limit; }

private:
	int32 Limit;
	TMap<FName, FReached> Known;
};

/** Why an audit with Params must run again given Changes: the first change that touches its footprint, else empty. A
 *  change whose users are past what Reach follows counts as touching it, since an unfollowed user may be one it reads.
 *  A held caller's audit is judged by OwnUsers. */
FString Touched(const FFootprint& Footprint, const TSharedPtr<FJsonObject>& Params, const FChangeSet& Changes, FReach& Reach);
/** The fingerprint of the files the footprint reads (empty for none). */
FString FilesPrint(const FFootprint& Footprint);

/** An audit's findings as canonical rows: its findings (problems, violations, issues, warnings) array, else its first
 *  array of objects; each row's JSON with sorted keys and no timings. */
TArray<FString> Findings(const TSharedPtr<FJsonObject>& Result);

/** One audit call, run in this request as a direct execute would be: validated against its schema, authorized for the
 *  caller, its reply captured. */
struct FAuditRun
{
	FString Capability;
	TSharedPtr<FJsonObject> Params;
	/** Filled by Prepare: the action (audit_placement) and the dispatch it resolved to. */
	FString Action;
	FString DispatchAction;
	TSharedPtr<FJsonObject> Arguments;
	bool bPending = false;
	bool bSuccess = false;
	FString ErrorCode;
	FString Message;
	TSharedPtr<FJsonObject> Result;
	double StartSeconds = 0;
	double Ms = 0;
};

/** Validates and authorizes Run for Principal as the gateway would; empty when it may run, else why not (ErrorCode set). */
FString Prepare(UEngineWireSubsystem& Subsystem, const FMcpCapabilityPrincipal& Principal, FAuditRun& Run);
/** Runs a prepared audit under StepId; bPending when its handler answers on a later tick (Collect takes the reply). */
void Dispatch(UEngineWireSubsystem& Subsystem, const FMcpCapabilityPrincipal& Principal, const FString& StepId,
	TSharedPtr<FMcpBridgeWebSocket> Socket, FAuditRun& Run);
/** Takes a pending audit's reply once it came; false while it has not. */
bool Collect(const FString& StepId, FAuditRun& Run);
/** Params as text with every object's keys sorted: the same call always reads the same. */
FString Canonical(const TSharedPtr<FJsonObject>& Params);

bool Handle(UEngineWireSubsystem& Subsystem, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
	TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpReprove
