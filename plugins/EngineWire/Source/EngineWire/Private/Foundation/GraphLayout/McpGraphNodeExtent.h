#pragma once

#include "CoreMinimal.h"

#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "Dom/JsonObject.h"

// Graph-node extent estimation shared by the Blueprint and Material node
// creation handlers.
//
// A node's real on-screen size is decided by Slate when the graph is drawn, so
// it does not exist on a headless automation path. Callers still have to place
// nodes by coordinate, and with no size information they cannot avoid stacking
// them — which is exactly how a material graph ends up with its parameter nodes
// overlapping. These estimates are derived from pin count and title length and
// are reported under names that say so, so nobody mistakes one for a
// measurement.
namespace McpGraphLayout
{
/** Slate metrics a default graph node is laid out with; approximate by design. */
inline constexpr float NodeTitleHeight = 48.0f;
inline constexpr float NodePinRowHeight = 28.0f;
inline constexpr float NodeMinWidth = 224.0f;
inline constexpr float NodeCharWidth = 9.0f;
inline constexpr float NodeTitlePadding = 64.0f;

/** From the title, which the node formats anew on every ask (a call node reads its function's metadata for it). */
inline float EstimateNodeWidth(const UEdGraphNode& Node)
{
	const FString Title = Node.GetNodeTitle(ENodeTitleType::ListView).ToString();
	return FMath::Max(NodeMinWidth, Title.Len() * NodeCharWidth + NodeTitlePadding);
}

inline float EstimateNodeHeight(const UEdGraphNode& Node)
{
	int32 InputRows = 0;
	int32 OutputRows = 0;
	for (const UEdGraphPin* Pin : Node.Pins)
	{
		if (Pin == nullptr || Pin->bHidden)
		{
			continue;
		}
		if (Pin->Direction == EGPD_Input)
		{
			++InputRows;
		}
		else
		{
			++OutputRows;
		}
	}
	return NodeTitleHeight + FMath::Max(InputRows, OutputRows) * NodePinRowHeight;
}

inline void EstimateNodeExtent(const UEdGraphNode& Node, float& OutWidth, float& OutHeight)
{
	OutWidth = EstimateNodeWidth(Node);
	OutHeight = EstimateNodeHeight(Node);
}

// Each node's estimated width, its title read once. Keep one for as long as nodes only move: placing the
// nodes of a large graph asked every title again for every place it tried, and took minutes.
class FNodeWidths
{
public:
	float Of(const UEdGraphNode& Node)
	{
		const float* Known = Widths.Find(&Node);
		return Known ? *Known : Widths.Add(&Node, EstimateNodeWidth(Node));
	}

private:
	TMap<const UEdGraphNode*, float> Widths;
};

/** Distance kept between a new node and its neighbours when refusing a stack. */
inline constexpr float NodeOverlapPadding = 24.0f;
/** Gap left between a refused node and the suggested free slot. */
inline constexpr float NodeSuggestGap = 48.0f;

/** One graph occupant, with everything a caller needs to pick a free slot. */
struct FGraphNodeOccupant
{
	FString Title;
	FString Name;
	int32 X = 0;
	int32 Y = 0;
	float Width = 0.0f;
	float Height = 0.0f;
};

// Pre-placement overlap test. Call with the new node's intended position and
// estimated extent BEFORE adding it to the graph: when it returns true the
// caller must NOT place the node and should report NODE_OVERLAP with the
// details from BuildNodeOverlapDetails instead.
//
// Two boxes count as overlapping when their estimated rectangles intersect
// after growing the new box by NodeOverlapPadding on every side, so nodes that
// merely touch edges still pass but anything a reader would call "stacked" is
// refused.
inline bool CheckGraphNodeOverlap(
	const UEdGraph* Graph, float NewX, float NewY, float NewW, float NewH, FNodeWidths& Widths,
	TArray<FGraphNodeOccupant>& OutOverlapping, float Padding = NodeOverlapPadding,
	const UEdGraphNode* IgnoreNode = nullptr)
{
	OutOverlapping.Reset();
	if (Graph == nullptr)
	{
		return false;
	}
	const float NewLeft = NewX - Padding;
	const float NewTop = NewY - Padding;
	const float NewRight = NewX + NewW + Padding;
	const float NewBottom = NewY + NewH + Padding;

	for (const UEdGraphNode* Other : Graph->Nodes)
	{
		// Callers that check AFTER adding the node to the graph must pass it
		// as IgnoreNode, otherwise every placement trivially "overlaps" itself
		// at its own coordinates.
		if (Other == nullptr || Other == IgnoreNode)
		{
			continue;
		}
		const float OtherLeft = static_cast<float>(Other->NodePosX);
		const float OtherTop = static_cast<float>(Other->NodePosY);
		const float OtherH = EstimateNodeHeight(*Other);
		// The width last, so a title is read only for a node beside the new box.
		if (NewRight <= OtherLeft || NewBottom <= OtherTop || OtherTop + OtherH <= NewY ||
			OtherLeft + Widths.Of(*Other) <= NewX)
		{
			continue;
		}
		FGraphNodeOccupant& Occupant = OutOverlapping.AddDefaulted_GetRef();
		Occupant.Title = Other->GetNodeTitle(ENodeTitleType::ListView).ToString();
		Occupant.Name = Other->GetName();
		Occupant.X = Other->NodePosX;
		Occupant.Y = Other->NodePosY;
		Occupant.Width = Widths.Of(*Other);
		Occupant.Height = OtherH;
	}
	return OutOverlapping.Num() > 0;
}

// Adds posX/posY plus the estimated extent to a node-creation result, and a
// human-readable overlap warning when the new node lands on top of others.
// Returns the warning text so the caller can also surface it on the receipt.
inline FString AddNodePlacementFields(const TSharedPtr<FJsonObject>& Result, const UEdGraphNode& Node)
{
	if (!Result.IsValid())
	{
		return FString();
	}
	float Width = 0.0f;
	float Height = 0.0f;
	EstimateNodeExtent(Node, Width, Height);
	Result->SetNumberField(TEXT("posX"), Node.NodePosX);
	Result->SetNumberField(TEXT("posY"), Node.NodePosY);
	Result->SetNumberField(TEXT("estimatedWidth"), Width);
	Result->SetNumberField(TEXT("estimatedHeight"), Height);

	FNodeWidths Widths;
	TArray<FGraphNodeOccupant> Occupants;
	if (!CheckGraphNodeOverlap(Node.GetGraph(), Node.NodePosX, Node.NodePosY, Width, Height, Widths, Occupants, 0.0f, &Node))
	{
		return FString();
	}
	TArray<FString> Overlapping;
	TArray<TSharedPtr<FJsonValue>> OverlapValues;
	for (const FGraphNodeOccupant& Occupant : Occupants)
	{
		Overlapping.Add(Occupant.Title);
		OverlapValues.Add(MakeShared<FJsonValueString>(Occupant.Title));
	}
	Result->SetArrayField(TEXT("overlappingNodes"), OverlapValues);

	const FString Warning = FString::Printf(
		TEXT("Node placed at (%d, %d) overlaps %d existing node(s): %s. ")
		TEXT("Estimated size is %.0fx%.0f; offset the next node by at least that ")
		TEXT("height to avoid stacking."),
		Node.NodePosX, Node.NodePosY, Overlapping.Num(),
		*FString::Join(Overlapping, TEXT(", ")), Width, Height);
	Result->SetStringField(TEXT("placementWarning"), Warning);
	return Warning;
}

// The free slot nearest (X, Y), tried on a lattice ring by ring (Chebyshev rings, so a ring's
// corner can lose to the next ring's edge by a little). "Right of the pile" alone walked a node
// placed in a crowded event row 24 piles along, then to the far right edge of the graph.
// PreferDX (+1 right, -1 left, 0 either): a slot on the other side is taken only when the preferred
// side has none within 4 more rings; a node run by a Branch landed up-left of it in a zig-zag chain.
bool FindNearestFreeSlot(const UEdGraph* Graph, float X, float Y, float W, float H, FNodeWidths& Widths,
	const UEdGraphNode* IgnoreNode, float& OutX, float& OutY, int32 PreferDX = 0);

// Packs the refusal payload for NODE_OVERLAP: the requested slot, every
// occupant (title, object name and full coordinates), and two suggested free
// slots — the nearest free one when Graph is given (else right of the pile) and
// one below the pile — so the caller (or the next AI) can re-run with a concrete
// position instead of guessing.
inline TSharedPtr<FJsonObject> BuildNodeOverlapDetails(
	float NewX, float NewY, float NewW, float NewH,
	const TArray<FGraphNodeOccupant>& Overlapping,
	FString& OutMessage, const UEdGraph* Graph = nullptr, const UEdGraphNode* IgnoreNode = nullptr)
{
	float RightEdge = NewX;
	float BottomEdge = NewY;
	TArray<FString> Names;
	TArray<TSharedPtr<FJsonValue>> OccupantValues;
	for (const FGraphNodeOccupant& Occupant : Overlapping)
	{
		RightEdge = FMath::Max(RightEdge, Occupant.X + Occupant.Width);
		BottomEdge = FMath::Max(BottomEdge, Occupant.Y + Occupant.Height);
		Names.Add(FString::Printf(TEXT("%s @ (%d, %d ~%.0fx%.0f)"),
			*Occupant.Title, Occupant.X, Occupant.Y, Occupant.Width, Occupant.Height));
		TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
		Entry->SetStringField(TEXT("title"), Occupant.Title);
		Entry->SetStringField(TEXT("name"), Occupant.Name);
		Entry->SetNumberField(TEXT("x"), Occupant.X);
		Entry->SetNumberField(TEXT("y"), Occupant.Y);
		Entry->SetNumberField(TEXT("estimatedWidth"), Occupant.Width);
		Entry->SetNumberField(TEXT("estimatedHeight"), Occupant.Height);
		OccupantValues.Add(MakeShared<FJsonValueObject>(Entry));
	}
	int32 SuggestedX = FMath::CeilToInt(RightEdge + NodeSuggestGap);
	int32 SuggestedY = FMath::CeilToInt(NewY);
	float FreeX = 0.0f;
	float FreeY = 0.0f;
	FNodeWidths Widths;
	const bool bNearest = FindNearestFreeSlot(Graph, NewX, NewY, NewW, NewH, Widths, IgnoreNode, FreeX, FreeY);
	if (bNearest)
	{
		SuggestedX = FMath::RoundToInt(FreeX);
		SuggestedY = FMath::RoundToInt(FreeY);
	}
	const int32 SuggestedBelowY = FMath::CeilToInt(BottomEdge + NodeSuggestGap);

	OutMessage = FString::Printf(
		TEXT("Node placement at (%d, %d ~%.0fx%.0f) overlaps %d existing node(s): %s. ")
		// Deliberately coordinates only, no parameter name: this refusal is
		// shared by callers that spell the position posX/posY and callers that
		// spell it nodePosition, so naming either one sends half of them
		// straight into an UNDECLARED_PARAMETER on the retry.
		TEXT("No node was created. Re-run at a free position — e.g. ")
		TEXT("(%d, %d) (%s) or (%d, %d) (below it); ")
		TEXT("`suggestedPosition` carries the same two points."),
		FMath::CeilToInt(NewX), FMath::CeilToInt(NewY), NewW, NewH,
		Overlapping.Num(), *FString::Join(Names, TEXT(", ")),
		SuggestedX, SuggestedY, bNearest ? TEXT("the nearest free spot") : TEXT("right of the pile"),
		FMath::CeilToInt(NewX), SuggestedBelowY);

	TSharedPtr<FJsonObject> Details = MakeShared<FJsonObject>();
	Details->SetBoolField(TEXT("success"), false);
	Details->SetNumberField(TEXT("requestedX"), NewX);
	Details->SetNumberField(TEXT("requestedY"), NewY);
	Details->SetNumberField(TEXT("requestedWidth"), NewW);
	Details->SetNumberField(TEXT("requestedHeight"), NewH);
	Details->SetArrayField(TEXT("overlappingNodes"), OccupantValues);
	TSharedPtr<FJsonObject> Suggested = MakeShared<FJsonObject>();
	Suggested->SetNumberField(TEXT("x"), SuggestedX);
	Suggested->SetNumberField(TEXT("y"), SuggestedY);
	Details->SetObjectField(TEXT("suggestedPosition"), Suggested);
	TSharedPtr<FJsonObject> SuggestedBelow = MakeShared<FJsonObject>();
	SuggestedBelow->SetNumberField(TEXT("x"), FMath::CeilToInt(NewX));
	SuggestedBelow->SetNumberField(TEXT("y"), SuggestedBelowY);
	Details->SetObjectField(TEXT("suggestedPositionBelow"), SuggestedBelow);
	return Details;
}

}
