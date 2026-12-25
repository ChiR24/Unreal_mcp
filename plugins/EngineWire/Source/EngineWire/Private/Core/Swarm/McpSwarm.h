// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "UObject/WeakObjectPtrTemplates.h"

class AActor;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

// Agents sharing one editor (Core/Swarm). Agents are told apart by their callers (the capability principal: give each
// agent its own token). Multi-User Editing (Concert) was weighed first: it joins editors in separate processes through a
// server, where these agents are callers of one editor, so it has no say over them; what is kept from it is the shape of
// its ledger (each change owned, per object, revertible alone).
//
// What each agent changed is kept per object: the editable properties' values as text when the agent first modified it
// (UObject::Modify, inside one of its requests), the actors it spawned, and the actors it deleted as copy text. Every
// later modification by anyone is stamped on a shared clock, so an agent's change can be undone alone when no one else
// touched that object since (rollback_agent), and a run of its changes can be set aside and merged back later, property
// by property, the later write winning where two agents wrote one property (branch: a replicated scene graph kept on
// disk, McpSwarmShelf.h). Leases (McpLeases.h) keep agents apart before they collide. The logs are in memory.
namespace McpSwarm
{
struct FShelf;
using FValues = TMap<FName, FString>;

/** One object an agent modified: its values before the agent's first modification since Mark. */
struct FTouched
{
	TWeakObjectPtr<UObject> Object;
	FString Path;
	FValues Before;
	uint64 Clock = 0;
};

/** An agent's changes since a mark: its whole run, or one branch of it (Branch names it). */
struct FAgentLog
{
	FString Branch, Level;
	bool bIncomplete = false;
	TArray<FTouched> Touched;
	/** Actors the agent spawned, and when. */
	TArray<TPair<TWeakObjectPtr<AActor>, uint64>> Spawned;
	/** Actors the agent deleted: their node (McpSwarmShelf.h), label and copy text, and when. */
	struct FDeleted { FString Node; FString Label; FString CopyText; uint64 Clock = 0; FString Level; };
	TArray<FDeleted> Deleted;
	/** Each actor's parent node when the agent first modified it or one of its components. */
	TMap<FString, FString> ParentBefore;
	/** A branch set aside: its changes taken off the level, kept as a replicated scene graph to merge. */
	bool bShelved = false;
	uint64 ShelvedAt = 0;
	TSharedPtr<FShelf> Shelf;
};

/** An actor's copy text, as a pasted selection is, and pasting it back (the actors made). */
FString CopyText(AActor& Actor);
TArray<AActor*> Paste(const FString& Text);

/** Starts and stops following modifications (the module's startup and shutdown). */
void Start();
void Stop();

/** The editable properties of Object as text, and setting them back (only those that differ; Only limits which). */
FValues Snapshot(const UObject& Object);
bool Matches(const UObject* Object, const FValues& Values);
int32 Restore(UObject& Object, const FValues& Values, const TSet<FName>* Only = nullptr);

/** Each agent's logs, oldest first; new changes go to the last (made on first use). */
TArray<FAgentLog>& LogsOf(const FString& Agent);
TMap<FString, TArray<FAgentLog>>& Logs();
/** Who modified Object after Clock other than Except (empty: no one). A branch shelved or merged counts as the write of
 *  the caller who shelved or merged it. */
FString TouchedAfter(const UObject& Object, uint64 Clock, const FString& Except);
/** TouchedAfter for the actor or any of its components: what removing the actor (a rollback, a shelve) takes with it.
 *  A component edit stamps the component only. */
FString ActorTouchedAfter(const AActor& Actor, uint64 Clock, const FString& Except);
uint64 Now();
/** Moves the shared clock up to Clock (a stamp read back from disk or another copy). */
void Witness(uint64 Clock);
/** The latest modification of Object (or, for an actor, of its components) after Clock by anyone but Except and the
 *  swarm's own replays; false when there is none. */
bool LatestWrite(const UObject& Object, uint64 Clock, const FString& Except, FString& OutWho, uint64& OutClock);
/** While held, modifications are Agent's branch being shelved or merged: stamped as that replay, kept out of every
 *  agent's log. */
struct FReplaying
{
	explicit FReplaying(const FString& Agent);
	~FReplaying();
};

/** The caller of RequestId (an error sent when there is none). */
bool CallerOf(UEngineWireSubsystem& Subsystem, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, FString& OutIdentity);

/** What undoing Log would write outside the calling request's paths (the actors it spawned and the objects it modified,
 *  and the level its deleted actors are pasted back into), named; empty when none is. A path-restricted caller writes
 *  only inside its prefixes, its rollback of another agent's changes included. */
TArray<FString> OutsideCaller(const FAgentLog& Log);
/** The objects of Log that anyone but Agent (another caller, or the editor's user) modified after Agent did. */
TArray<TSharedPtr<FJsonValue>> WrittenSince(const FAgentLog& Log, const FString& Agent);

/** Undoes an agent's changes (all, or those after its last mark), each object alone; returns the reply. */
TSharedPtr<FJsonObject> Rollback(const FString& Agent, bool bForce, int32& OutUndone, int32& OutConflicts);

bool HandleLease(UEngineWireSubsystem& Subsystem, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleAgents(UEngineWireSubsystem& Subsystem, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleRollback(UEngineWireSubsystem& Subsystem, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleBranch(UEngineWireSubsystem& Subsystem, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpSwarm
