// McpEditorCheckpointPoints.h — the open restore points of control_editor restore_point, one per caller, and the content
// each has seen created, removed or saved since it opened.
#pragma once

#include "CoreMinimal.h"

namespace McpEditorCheckpoint
{
// One per caller (McpCapabilityPrincipal::CallOwner; "" for a request no caller is on record for, as an editor test's):
// the editor's one undo history is every caller's, and one point shared by all let any caller read or end another's, or
// be kept by it from opening its own.
struct FCheckpoint
{
    FString Caller;
    bool bHeld = false; // the caller is held to paths: it is shown, and undoes, only its own steps and its own content
    FString Run;        // a script's own point: its request, the only one whose steps a rollback undoes
    FString Label;
    FGuid Marker; // the live step on top at begin; invalid when the stack was empty
    TArray<FString> Added, Removed, Saved;
    TArray<FString> AddedByMcp; // of Added, those a request through this server made (the point's caller's, when held)
    TArray<FString> AddedByRun; // of those, the ones the script's own request (Run) made, none another call made meanwhile
};

// The caller being served, "" with none on record.
FString CallerNow();

// Caller's open point, or null.
FCheckpoint* FindPoint(const FString& Caller);

// Opens Caller's point (none is open for it) for the caller being served: from now, what content is created, removed or
// saved is noted in it, as in every open point.
FCheckpoint& OpenPoint(const FString& Caller);

// Closes Caller's point; with the last one the engine delegates are unbound. CloseAllPoints closes every one (a module
// unload, as Live Coding does, must leave no delegate behind).
void ClosePoint(const FString& Caller);
void CloseAllPoints();

// Of Paths, those Point's caller may be told of: every one for a caller not held to paths, else its own content.
TArray<FString> Shown(const FCheckpoint& Point, const TArray<FString>& Paths);
} // namespace McpEditorCheckpoint
