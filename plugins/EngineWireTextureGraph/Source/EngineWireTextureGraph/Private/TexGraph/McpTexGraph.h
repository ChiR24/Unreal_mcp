// Copyright (c) 2025 EngineWire Contributors
#pragma once

// PBR texture graph compilation: a node DAG in JSON compiled into a Texture Graph asset.
// - Front end: nodes with a type (a Texture Graph expression), literal parameters and inputs wired from other nodes'
//   pins; ids unique, every input's source a node of the graph, each input pin driven once.
// - Order: Kahn's algorithm (1962). Nodes left when the queue empties lie on a cycle, and one is reported as the
//   cycle itself (a walk along unfinished edges until a node repeats), so a loop is named, not just detected.
// - Dead code: only nodes an Output node depends on (reverse reachability) are built; the rest are named and dropped.
// - Common subexpressions: in topological order, a node whose type, parameters and (already merged) inputs equal an
//   earlier one's is the same value (hash-consing), so it is built once and its consumers wired to the first.
// - Waves: each node's longest path from a source, the levels the graph can evaluate in parallel.
// Pins are checked by the engine's own rules when the graph is built (UTG_Graph::ArePinsCompatible).

#include "CoreMinimal.h"

class FJsonObject;
class FJsonValue;

namespace McpTexGraph
{
/** An input: the source node and its output pin (empty: that node's first output). */
struct FSource
{
	FString Node;
	FString Pin;
	bool operator==(const FSource& O) const { return Node == O.Node && Pin == O.Pin; }
};

struct FNodeSpec
{
	FString Id;
	FString Type;
	/** Output nodes: the graph output's name (BaseColor, Normal...). */
	FString OutputName;
	/** Literal pin values as text, by pin name. */
	TMap<FString, FString> Params;
	/** Wired pins: pin name -> source. */
	TMap<FString, FSource> Inputs;
	/** Output nodes: export settings (width, height, format...). */
	TSharedPtr<FJsonObject> Settings;
	bool IsOutput() const { return Type == TEXT("Output"); }
};

struct FCompiled
{
	/** The nodes to build, in topological order. */
	TArray<FNodeSpec> Order;
	/** Wave per node of Order (0: no inputs). */
	TArray<int32> Waves;
	/** Nodes no output depends on. */
	TArray<FString> Dead;
	/** Merged duplicates: id -> the node kept. */
	TMap<FString, FString> Merged;
	int32 Edges = 0;
};

/** A JSON value as a pin's text: numbers, booleans, strings, {r, g, b, a} colours and {x, y, z, w} vectors. */
bool ValueText(const TSharedPtr<FJsonValue>& Value, FString& Out);
/** The payload's nodes; false with Code and Why on a malformed one. */
bool Parse(const TSharedPtr<FJsonObject>& Payload, TArray<FNodeSpec>& Out, FString& Code, FString& Why);
/** Orders, prunes and merges; false (GRAPH_CYCLE, UNKNOWN_NODE, NO_OUTPUT, DUPLICATE_OUTPUT) with the reason. */
bool Compile(const TArray<FNodeSpec>& Nodes, FCompiled& Out, FString& Code, FString& Why);
} // namespace McpTexGraph
