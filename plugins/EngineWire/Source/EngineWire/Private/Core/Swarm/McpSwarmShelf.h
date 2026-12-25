// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Foundation/SceneCrdt/McpSceneCrdt.h"

class AActor;

// A shelved branch as a replicated scene graph (McpSceneCrdt.h), and the level's own graph it merges into. Nodes are
// actors by their actor GUID (actor:<guid>, the identity One File Per Actor names files by) or other objects by path
// (object:<path>); a property of an actor's component is keyed by the component's path inside the actor
// (StaticMeshComponent0|StaticMesh). Actors that exist before a branch carry a base add, stamped 0 by level for that node, so a
// branch's delete of one is a remove that saw it; an actor another caller modified since is added again (an edit wins
// over a concurrent delete). Branches and the level's graph are kept on disk, a file per node, under
// Saved/EngineWire/Branches, so they outlive the editor; stamps read back move the shared clock past them (Lamport).
namespace McpSwarm
{
struct FAgentLog;
struct FShelf
{
	FString Agent, Name, Level;
	bool bReadable = true;
	uint64 ShelvedAt = 0;
	McpSceneCrdt::FReplica Graph;
	/** Each key's value before the branch, by node: the base a level write since is told apart from. */
	TMap<FString, TMap<FString, FString>> Base;
	/** Actors the branch spawned, by node: their copy text, pasted on merge. */
	TMap<FString, FString> Copies;
	/** Original actors removed by the branch. Recovery evidence, not additions to paste on merge. */
	TMap<FString, FString> RemovedCopies;
	/** Each actor's parent before the branch (node, empty for none). */
	TMap<FString, FString> ParentBefore;
	/** The level's graph only: nodes whose actor was pasted back under a new GUID, and that GUID. */
	TMap<FString, FString> Aliases;
};

/** The base add every actor present before a branch carries. */
McpSceneCrdt::FOp BaseAdd(const FString& Node);

/** The node an object belongs to, and its path inside that node's actor (empty for the actor or a non-actor). */
FString NodeOf(const UObject& Object, FString& OutSubpath);
FString KeyOf(const FString& Subpath, FName Property);
/** The object and property a node's key names, or null. */
UObject* Resolve(const FString& Node, const FString& Key, FName& OutProperty);
/** The level's actor for a node: by GUID, or the actor pasted for it. */
AActor* FindNode(const FString& Node);
void Alias(const FString& Node, AActor* Actor);
FString ParentNodeOf(const AActor& Actor);
/** Attaches Actor to the node's actor (keeping its world transform), or detaches it for an empty or missing node. */
void AttachTo(AActor& Actor, const FString& ParentNode);

/** A branch kept on disk (true when written), loaded back, and dropped. */
bool ShelfExists(const FString& Agent, const FString& Name);
bool SaveShelf(const FShelf& Shelf);
bool LoadShelf(const FString& Agent, const FString& Name, FShelf& Out);
bool DropShelf(const FString& Agent, const FString& Name);

/** Pastes an actor's copy text into the level; the actor made, or null. */
AActor* PasteOne(const FString& CopyText);

/** Merges a shelved branch into the level's graph and the level: prefer is later (the later write wins, the default),
 *  branch or level for a property both wrote. Returns the reply (counts and conflicts). */
TSharedPtr<FJsonObject> MergeShelf(const FShelf& Shelf, const FString& Prefer, int32& OutSet, int32& OutConflicts);
/** The nodes whose actors a merge of Shelf would attach again: the branch's moves, and other nodes' moves that the
 *  branch's make a cycle of, or no longer do. Changes nothing. */
TArray<FString> MergeReattaches(const FShelf& Shelf);

/** The level's graph: every merged branch's operations and the level writes merges found; saved after each merge. */
FShelf& LevelGraph();
bool SaveLevelGraph();
FString CurrentLevel();
TSharedPtr<FShelf> Shelve(const FString& Agent, FAgentLog& Branch, FString& Failure);
} // namespace McpSwarm
