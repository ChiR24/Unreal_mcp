// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

// What holds a fractured structure up, the part of verify_destruction that never touches the engine. Pieces are nodes,
// a contact between two pieces is an edge, and anchored pieces (held by the ground or set kinematic) rest on a virtual
// ground node. A piece with no path to the ground falls as soon as the simulation starts. A piece whose loss cuts the
// ground off from others is a load-bearing piece: the articulation points of the graph seen from the ground, found in
// one depth-first search (Hopcroft and Tarjan 1973) with the mass each one holds up summed over the subtrees it cuts off.
// Iterative, so a structure of thousands of pieces cannot overflow the stack.
namespace McpSupportGraph
{
struct FGraph
{
	TArray<double> Mass;            // kg per piece
	TArray<bool> Anchored;          // rests on the ground
	TArray<TPair<int32, int32>> Contacts;
};

struct FBearing
{
	int32 Piece = INDEX_NONE;
	double HeldMass = 0.0;          // kg that falls when this piece breaks (itself not counted)
	int32 HeldPieces = 0;
};

struct FSupport
{
	TArray<int32> Unsupported;      // pieces with no path to the ground
	double UnsupportedMass = 0.0;
	TArray<FBearing> Bearing;       // load-bearing pieces, most mass held first
	int32 Components = 0;           // groups of touching pieces
};

FSupport Analyse(const FGraph& Graph);
} // namespace McpSupportGraph
