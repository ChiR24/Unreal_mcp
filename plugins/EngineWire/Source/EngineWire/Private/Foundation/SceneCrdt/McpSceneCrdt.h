// Copyright (c) 2025 EngineWire Contributors

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

// A scene graph several editors (agents, branches) change apart and merge in any order, every copy ending the same.
// Three conflict-free replicated types over one operation log, each operation stamped on a Lamport clock (counter, then
// replica, so stamps are unique and totally ordered):
// - which nodes exist: an add-wins set (an add carries a fresh tag; a remove takes away only the tags it had seen, so
//   an add the remover had not seen survives it);
// - what each node is attached to: the move operation of Kleppmann, Mulligan, Gomes, Beresford and Kleppmann, "A
//   highly-available move operation for replicated trees" (2021). Moves are kept in stamp order; one arriving out of
//   order undoes the later moves, applies, and redoes them, and a move that would put a node under itself is skipped
//   where it falls in that order, so every copy keeps the same tree and none ever holds a cycle;
// - each node's properties: a last-writer-wins register per (node, key).
// Applying an operation twice, or operations in any order, gives the same state.
namespace McpSceneCrdt
{
struct FStamp
{
	uint64 Counter = 0;
	FString Replica;
	bool operator<(const FStamp& Other) const { return Counter != Other.Counter ? Counter < Other.Counter : Replica < Other.Replica; }
	bool operator==(const FStamp& Other) const { return Counter == Other.Counter && Replica == Other.Replica; }
	FString Key() const { return FString::Printf(TEXT("%llu@%s"), Counter, *Replica); }
};

enum class EOp : uint8
{
	Add,
	Remove,
	Move,
	Set
};

struct FOp
{
	EOp Kind = EOp::Add;
	FStamp Stamp;
	FString Node;
	/** Move: the new parent (empty: the root). */
	FString Parent;
	/** Set: the property and its value. */
	FString Key, Value;
	/** Remove: the add tags it had seen. */
	TArray<FString> Observed;
};

TSharedPtr<FJsonObject> ToJson(const FOp& Op);
/** False when Json is not an operation. */
bool FromJson(const TSharedPtr<FJsonObject>& Json, FOp& Out);

class FReplica
{
public:
	explicit FReplica(const FString& InId = FString()) : Id(InId) {}

	/** Local operations: stamped, applied and logged; each returns the operation to send to the other copies. */
	FOp Add(const FString& Node);
	FOp Remove(const FString& Node);
	FOp Move(const FString& Node, const FString& Parent);
	FOp Set(const FString& Node, const FString& Key, const FString& Value);

	/** Applies an operation from anywhere; false when it was applied before. */
	bool Apply(const FOp& Op);
	/** Applies every operation of Other this copy lacks; returns how many. */
	int32 Merge(const FReplica& Other);

	const FString& Name() const { return Id; }
	/** The Lamport clock: the highest counter seen. Witness moves it up to a counter seen elsewhere. */
	uint64 Time() const { return Clock; }
	void Witness(uint64 Counter) { Clock = FMath::Max(Clock, Counter); }
	const TArray<FOp>& Log() const { return Ops; }
	bool Alive(const FString& Node) const;
	TArray<FString> Nodes() const;
	/** The node's parent (empty: the root, or never attached). */
	FString ParentOf(const FString& Node) const;
	/** True when Ancestor is Node's parent, or its parent's, and so on. */
	bool IsAncestor(const FString& Ancestor, const FString& Node) const;
	const FString* ValueOf(const FString& Node, const FString& Key) const;
	TMap<FString, FString> Properties(const FString& Node) const;
	/** Every node touched by an operation, alive or not. */
	TArray<FString> Known() const;
	/** The state as canonical text: equal for equal states. */
	FString Digest() const;

private:
	struct FMoveRecord
	{
		FOp Op;
		bool bHadParent = false;
		FString OldParent;
	};
	FStamp Next();
	void DoMove(FMoveRecord& Record);
	void UndoMove(const FMoveRecord& Record);

	FString Id;
	uint64 Clock = 0;
	TArray<FOp> Ops;
	TSet<FString> Seen;
	TMap<FString, TSet<FString>> AddTags, RemovedTags;
	TMap<FString, TMap<FString, TPair<FStamp, FString>>> Registers;
	TArray<FMoveRecord> Moves;
	TMap<FString, FString> Parents;
};
} // namespace McpSceneCrdt
