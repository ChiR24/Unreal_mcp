// McpEditorCheckpointPoints.h — the open restore points of control_editor restore_point, one per caller, and the content
// each has seen created, removed or saved since it opened.
#pragma once

#include "Domains/ControlEditor/Checkpoint/McpEditorCheckpoint.h"

namespace McpEditorCheckpoint
{
// One per caller (McpCapabilityPrincipal::CallOwner; "" for a request no caller is on record for, as an editor test's):
// the editor's one undo history is every caller's, and one point shared by all let any caller read or end another's, or
// be kept by it from opening its own.
struct FCheckpoint
{
    FString Caller;
    FString Run;        // a script's own point: its request, the only one whose steps a rollback undoes
    FString Label;
    FName Level; // the one open when it opened
    FGuid Marker; // the live step on top at begin; invalid when the stack was empty
    // The live steps when the buffer last changed, and whether it was reset since begin with live steps in it: a point
    // that began on an empty stack has no marker to lose, so its rollback would undo nothing and say it succeeded.
    int32 LastLive = 0;
    bool bCleared = false;
    TArray<FString> Added, Removed, Saved;
    FRunFiles Files; // complete, never exposed as the checkpoint's display list
    bool Owns(const FString& Request) const;
    void NoteSave(UPackage& Package, const FString& Request);
    TMap<FString, FString> AddedByMcp; // of Added, those a request through this server made, and whose call made each
    TArray<FString> AddedByRun; // of those, the ones the script's own request (Run) or its later steps made
    // The packages known to have been there when the point opened: those only in memory then, and those with a file at their
    // first save since. The registry is told of a new asset at a first save and at every import over one as well, and what was
    // there before is nothing the calls since made: cleanupCall offered it for deletion, and a recipe's test run deleted it.
    TSet<FName> Before;
};

// The caller being served, "" with none on record.
FString CallerNow();
// Whether the caller being served is held to paths. Asked on every call, never kept with a point: a settings change can
// hold a caller (the same caller) whose point opened while it was not.
bool HeldNow();
// Whether a script other than Run (any caller's) runs under a point of its own. Scripts run one at a time: one waiting on
// a step that answers later keeps its point, and another script's steps in the one history would block its rollback.
bool OtherScriptRunning(const FString& Run);
// Whether a script runs that has another level open than it found. A session that works in one level borrows the editor from another's
// that way, and a call of theirs served between two of its steps would land in the wrong level without a word.
bool ScriptIsAway();

// Caller's open point, or null.
FCheckpoint* FindPoint(const FString& Caller);

// Opens Caller's point (none is open for it) for the caller being served: from now, what content is created, removed or
// saved is noted in it, as in every open point.
FCheckpoint& OpenPoint(const FString& Caller);

// Closes Caller's point; with the last one the engine delegates are unbound. CloseAllPoints closes every one (a module
// unload, as Live Coding does, must leave no delegate behind).
void ClosePoint(const FString& Caller);
void CloseAllPoints();

// Of Paths, those the caller being served may be told of: every one for a caller not held to paths, else its own content.
TArray<FString> Shown(const TArray<FString>& Paths);
} // namespace McpEditorCheckpoint
