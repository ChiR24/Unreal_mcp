// Copyright (c) 2025 EngineWire Contributors
#pragma once

// Asset locks: which files an edit touches, who holds them, and taking them all or none.
//
// Unreal assets are binary: two people editing one .uasset cannot be merged, so the later submit loses the other's work.
// An edit is safe only when every file it will save is held by the editor that makes it (checked out exclusively in
// Perforce, locked in Subversion) and is at the server's head revision. The files an edit saves are its closure: the
// asset itself; for a rename or a delete, also every package that references it (the editor rewrites their references,
// and through a redirector, the redirector's referencers); for actors of a World Partition level saved one file per
// actor, each actor's own package instead of the map. Each file's provider state is read in one batched status update
// and classed (held, lockable, locked_by_other, not_at_head, other_branch, conflicted, not_controlled, unlockable).
// Taking the locks is two-phase, all or nothing: nothing is checked out unless no file is blocked; then every lockable
// file is checked out in one batch and read back, and if any did not come out held, those this call checked out are
// reverted, so a failed acquire leaves the files as they were. Releasing reverts only held files with no changes.
// The classing and the plans are pure; the provider is reached through the editor's source control module.

#include "CoreMinimal.h"

class FJsonObject;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

namespace McpLocks
{
// A file's revision-control state as a provider reports it.
struct FState
{
	bool bKnown = false, bControlled = false, bCheckedOut = false, bCheckedOutOther = false, bCurrent = true, bAdded = false;
	bool bDeleted = false, bModified = false, bConflicted = false, bCanCheckout = false, bOtherBranch = false, bOnDisk = true;
	FString Who, Branches;
};

// One file an edit saves.
struct FFile
{
	FString File, Package, Why;
	FState State;
	FString Class, Detail;
	// Perforce only: the file type that decides whether a checkout is exclusive (binary+l), when read.
	FString FileType;
	bool bExclusive = true;
};

/** A file's class: held, lockable, new (not on the server yet), locked_by_other, not_at_head, other_branch, conflicted, unlockable or unknown. */
FString Classify(const FState& State, FString& OutDetail);

/** Whether a checked-out file is held by this editor on the provider named Provider. Not on Git, the engine's provider
 *  without checkouts: it reports every tracked file checked out (IsCheckedOut is IsSourceControlled there) and none held
 *  by another, so its checked out says only that the file is tracked. */
bool CheckOutHolds(const FString& Provider);

/** Whether the class stops an edit (another holds it, it is behind the server, conflicted, or edited on another branch). */
bool Blocks(const FString& Class);

/** Classes every file and answers the report: verdict (free, blocked), files, blockers, counts by class. */
TSharedPtr<FJsonObject> Report(TArray<FFile>& Files, const FString& Provider, const FString& Operation, bool bRequireLocks);

/** The files to check out in an acquire: the lockable ones. Empty with OutBlocked set when anything blocks. */
TArray<int32> AcquirePlan(const TArray<FFile>& Files, bool bRequireLocks, bool& OutBlocked);

/** After the checkout was read back: the files this call checked out that must be reverted because not all came out held. */
inline bool MayRevertCheckout(const FFile& Before, const FFile& After)
{
    const auto Clean = [](const FState& S) {
        return S.bKnown && S.bControlled && S.bOnDisk && S.bCurrent && !S.bModified && !S.bAdded && !S.bDeleted &&
            !S.bConflicted && !S.bOtherBranch && !S.bCheckedOutOther;
    };
    return Clean(Before.State) && Clean(After.State) && !Before.State.bCheckedOut && Before.State.bCanCheckout &&
        After.State.bCheckedOut && !Before.File.IsEmpty() && Before.File == After.File;
}
TArray<int32> RollbackPlan(const TArray<FFile>& Before, const TArray<FFile>& After, const TArray<int32>& Asked);

/** The files a release reverts: held with no changes; OutKept the held ones with changes, which stay held. */
TArray<int32> ReleasePlan(const TArray<FFile>& Files, TArray<int32>& OutKept);

// Perforce: a typemap line (p4 typemap), and whether a type checks files out exclusively.
struct FTypeMapLine
{
	FString Type, Path;
	bool bExclude = false;
};

/** The lines of `p4 -ztag typemap -o` output (TypeMap0, TypeMap1...), a leading '-' on a path marking an exclusion. */
TArray<FTypeMapLine> ParseTypeMap(const FString& ZtagOutput);

/** Perforce wildcard match of a depot path: '...' any run of characters, '*' any run within one directory, %%1-%%9 as '*'. */
bool PerforceMatch(const FString& Pattern, const FString& DepotPath, bool bCaseSensitive);

/** The type the typemap gives a depot path (the last line matching it wins, an exclusion line clearing it). Empty: none. */
FString TypeMapType(const TArray<FTypeMapLine>& Lines, const FString& DepotPath, bool bCaseSensitive);

/** Whether a Perforce file type is exclusive (+l among its modifiers). */
bool IsExclusiveType(const FString& Type);

/** The records of p4 -ztag output: one map per record, by field. */
TArray<TMap<FString, FString>> ParseZtag(const FString& Output);

/** Runs Exe with Args, its stdout and stderr into OutStdOut, ending it after Seconds or once the editor is asked to quit.
 * False: it was ended (OutCode -1); a process that did not start answers true with OutCode -1. Blocks, so it runs off
 * the game thread. */
bool RunWithTimeLimit(const FString& Exe, const FString& Args, double Seconds, FString& OutStdOut, int32& OutCode);

/** Perforce: the provider's connection as p4 global options (none when it uses P4CONFIG). Game thread: reads its settings. */
FString PerforceConnection();

/** Perforce: each file's type through the p4 command line, with Connection (fstat headType; the typemap for files not on
 * the server). Blocks for up to 20 s a command, so it runs on a worker thread. False: no p4 on the PATH, or it failed or
 * did not answer in time (OutError). */
bool ReadPerforceTypes(TArray<FFile>& Files, const FString& Connection, FString& OutError);

/** The closure of an edit: Operation edit, rename or delete on packages, and actors of the editor level by label or name. */
TArray<FFile> Closure(const TArray<FString>& Packages, const TArray<FString>& Actors, const FString& Operation, TArray<FString>& OutUnknown, TArray<FString>& OutRefused);

/** Reads every file's state from the provider in one batched update (Perforce: also its file type). False: provider off. */
bool ReadStates(TArray<FFile>& Files, FString& OutProvider);

/** Each file's state as the provider last reported it, with no update of its own: for a caller that has just had the
 *  provider update these files (a status pass of their folders), so they are not asked about twice. Game thread. */
void ReadCachedStates(TArray<FFile>& Files);

/** Checks out (bCheckOut) or reverts the files at Which, in one batch. */
bool RunOnFiles(const TArray<FFile>& Files, const TArray<int32>& Which, bool bCheckOut);

bool HandleVerifyAssetLocks(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleAcquireAssetLocks(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleReleaseAssetLocks(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpLocks
