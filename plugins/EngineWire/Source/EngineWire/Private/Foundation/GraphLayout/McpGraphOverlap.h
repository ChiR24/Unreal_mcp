#pragma once

#include "Foundation/GraphLayout/McpGraphNodeExtent.h"

namespace McpGraphLayout
{
// For a node already added at (PosX, PosY): when it overlaps another node,
// removes it from Graph, fills OutMessage/OutDetails (coordinates and free
// slots) and returns true, so the caller replies NODE_OVERLAP. bAutoPlace first
// moves it right to the first free slot: a call that named no position could
// only answer the refusal by retrying, and one that named a taken position
// spent a call resending the node one row down (MovedNote says where it went).
// Every single-node create passes it; a row too full to fit it is refused.
inline bool RefuseOverlappingNode(UEdGraph* Graph, UEdGraphNode* Node, float PosX, float PosY,
	FString& OutMessage, TSharedPtr<FJsonObject>& OutDetails, bool bAutoPlace = false)
{
	float Width = 0.0f;
	float Height = 0.0f;
	EstimateNodeExtent(*Node, Width, Height);
	FNodeWidths Widths;
	TArray<FGraphNodeOccupant> Overlapping;
	bool bOverlaps = CheckGraphNodeOverlap(Graph, PosX, PosY, Width, Height, Widths, Overlapping, NodeOverlapPadding, Node);
	for (int32 Step = 0; bOverlaps && bAutoPlace && Step < 32; ++Step)
	{
		for (const FGraphNodeOccupant& Occupant : Overlapping)
		{
			PosX = FMath::Max(PosX, Occupant.X + Occupant.Width + NodeSuggestGap);
		}
		Node->NodePosX = PosX;
		bOverlaps = CheckGraphNodeOverlap(Graph, PosX, PosY, Width, Height, Widths, Overlapping, NodeOverlapPadding, Node);
	}
	if (!bOverlaps)
	{
		return false;
	}
	Graph->RemoveNode(Node);
	OutDetails = BuildNodeOverlapDetails(PosX, PosY, Width, Height, Overlapping, OutMessage, Graph);
	return true;
}

// For a node just added at a position nobody named: moves it down below what it would sit on, to the first free
// slot, as a column of events grows. Events added with no position all landed at (0, 0), one on another, and the
// next node a caller placed beside them was refused for overlapping the pile.
inline void MoveToFreeSlot(UEdGraph* Graph, UEdGraphNode* Node)
{
	if (!Graph || !Node)
	{
		return;
	}
	float Width = 0.0f;
	float Height = 0.0f;
	EstimateNodeExtent(*Node, Width, Height);
	FNodeWidths Widths;
	TArray<FGraphNodeOccupant> Overlapping;
	for (int32 Step = 0; Step < 64 &&
		CheckGraphNodeOverlap(Graph, Node->NodePosX, Node->NodePosY, Width, Height, Widths, Overlapping, NodeOverlapPadding, Node); ++Step)
	{
		int32 Below = Node->NodePosY;
		for (const FGraphNodeOccupant& Occupant : Overlapping)
		{
			Below = FMath::Max(Below, Occupant.Y + FMath::CeilToInt(Occupant.Height + NodeSuggestGap));
		}
		Node->NodePosY = Below;
	}
}

// A node call that named no position, which RefuseOverlappingNode places instead of refusing.
inline bool NamesNoPosition(const TSharedPtr<FJsonObject>& Payload)
{
	return Payload.IsValid() && !Payload->HasField(TEXT("x")) && !Payload->HasField(TEXT("posX")) &&
		!Payload->HasField(TEXT("y")) && !Payload->HasField(TEXT("posY"));
}

// What a reply adds when a named position was taken and the node was placed beside it instead.
inline FString MovedNote(const TSharedPtr<FJsonObject>& Payload, const UEdGraphNode& Node, float RequestedX)
{
	return NamesNoPosition(Payload) || FMath::IsNearlyEqual(static_cast<float>(Node.NodePosX), RequestedX) ? FString()
		: FString::Printf(TEXT(" The position given overlapped another node, so it was placed at (%d, %d)."), Node.NodePosX, Node.NodePosY);
}
}
