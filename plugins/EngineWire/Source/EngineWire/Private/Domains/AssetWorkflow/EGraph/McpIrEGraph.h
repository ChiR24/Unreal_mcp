// Copyright (c) 2025 EngineWire Contributors
//
// What every graph IR language of the e-graph shares (materials, Blueprints): how a lowered graph remembers where each
// class came from and which inputs read the values the e-graph computes, so a writer can turn an extracted choice back
// into graph IR ops that keep what already computes the chosen form.

#pragma once

#include "CoreMinimal.h"
#include "McpEGraph.h"

namespace McpIrEGraph
{
/** Where a class came from in the lowered graph, so a writer can keep a node instead of making a new one. */
struct FOrigin
{
	FString Node;
	int32 Output = 0;
	FName Op;
};

/** An input that reads a value the e-graph computes: a root of the asset (a Material output pin, an impure Blueprint
 *  node's input), or an input of an opaque node. */
struct FConsumer
{
	FString Node;
	FString Pin;
	int32 PinIndex = 0;
	FMcpEClassId Class = INDEX_NONE;
};

struct FLowering
{
	/** Every node a consumer's value depends on (what the e-graph models); the rest of the graph is untouched. */
	TSet<FString> Reachable;
	TArray<FConsumer> Consumers;
	/** Class at lowering -> the nodes that computed it. */
	TMultiMap<FMcpEClassId, FOrigin> Origins;
	/** Opaque key symbol -> every node (and output) of that key, with the class it lowered to. One key is one kind of
	 *  expression with one set of settings: expressions of a key with different inputs are different values. */
	TMultiMap<FName, TPair<FMcpEClassId, FOrigin>> OpaqueOwners;
	/** Nodes kept even when nothing reads them any more (material parameters, so instances keep their overrides). */
	TSet<FString> Parameters;
	/** Nodes modelled as math (so a writer may remove them when no longer used). */
	int32 MathNodes = 0;
	int32 OpaqueNodes = 0;
	TArray<FString> Notes;
};

/** The node that computes an opaque value of Key in Class: one of that key lowered to the class (any of them when
 *  several computed the same value). Null when none did. */
inline const FOrigin* OpaqueOwner(const FLowering& Lowering, const FMcpEGraph& Graph, FName Key, FMcpEClassId Class)
{
	for (auto It = Lowering.OpaqueOwners.CreateConstKeyIterator(Key); It; ++It)
	{
		if (Graph.Find(It.Value().Key) == Graph.Find(Class))
		{
			return &It.Value().Value;
		}
	}
	return nullptr;
}

struct FWriteStats
{
	int32 Kept = 0;
	int32 Added = 0;
	int32 Removed = 0;
	int32 Rewired = 0;
};
} // namespace McpIrEGraph
