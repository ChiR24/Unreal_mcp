#include "Foundation/GraphLayout/McpGraphNodeExtent.h"

#include "Algo/BinarySearch.h"

namespace McpGraphLayout
{
namespace
{
constexpr float SlotStep = 48.0f;
constexpr int32 MaxRings = 40;
constexpr int32 SlotsPerAxis = 2 * MaxRings + 1;

// One axis of the slot lattice: where the new box would start in each slot, and where it would end, grown by the padding.
struct FSlotAxis
{
	TArray<float> Starts;
	TArray<float> Ends;

	FSlotAxis(float Origin, float Size)
	{
		for (int32 At = -MaxRings; At <= MaxRings; ++At)
		{
			const float Start = Origin + At * SlotStep;
			Starts.Add(Start);
			Ends.Add(Start + Size + NodeOverlapPadding);
		}
	}

	// The slots a node from NodeStart to NodeEnd is in the way of, a single run: OutFirst up to, not including, OutEnd.
	void Taken(float NodeStart, float NodeEnd, int32& OutFirst, int32& OutEnd) const
	{
		OutFirst = Algo::UpperBound(Ends, NodeStart);
		OutEnd = Algo::LowerBound(Starts, NodeEnd);
	}
};

// Every slot some node is in the way of, by the same edges CheckGraphNodeOverlap compares. Each node marks the slots it
// covers; asking CheckGraphNodeOverlap slot by slot compared every node again for each of up to 6,560 slots.
TArray<bool> TakenSlots(const UEdGraph& Graph, const FSlotAxis& Columns, const FSlotAxis& Rows, FNodeWidths& Widths,
	const UEdGraphNode* IgnoreNode)
{
	TArray<bool> Taken;
	Taken.Init(false, SlotsPerAxis * SlotsPerAxis);
	for (const UEdGraphNode* Node : Graph.Nodes)
	{
		if (Node == nullptr || Node == IgnoreNode)
		{
			continue;
		}
		const float Left = static_cast<float>(Node->NodePosX);
		const float Top = static_cast<float>(Node->NodePosY);
		int32 FirstRow = 0;
		int32 EndRow = 0;
		Rows.Taken(Top, Top + EstimateNodeHeight(*Node), FirstRow, EndRow);
		if (FirstRow >= EndRow || Left >= Columns.Ends.Last())
		{
			continue;
		}
		int32 FirstColumn = 0;
		int32 EndColumn = 0;
		Columns.Taken(Left, Left + Widths.Of(*Node), FirstColumn, EndColumn);
		for (int32 Column = FirstColumn; Column < EndColumn; ++Column)
		{
			for (int32 Row = FirstRow; Row < EndRow; ++Row)
			{
				Taken[Column * SlotsPerAxis + Row] = true;
			}
		}
	}
	return Taken;
}
} // namespace

bool FindNearestFreeSlot(const UEdGraph* Graph, float X, float Y, float W, float H, FNodeWidths& Widths,
	const UEdGraphNode* IgnoreNode, float& OutX, float& OutY, int32 PreferDX)
{
	if (Graph == nullptr)
	{
		return false;
	}
	constexpr int32 OtherSideGraceRings = 4;
	const FSlotAxis Columns(X, W);
	const FSlotAxis Rows(Y, H);
	const TArray<bool> Taken = TakenSlots(*Graph, Columns, Rows, Widths, IgnoreNode);
	struct FPick { int32 Distance = MAX_int32; int32 Column = 0; int32 Row = 0; };
	const auto Take = [&](const FPick& Pick)
	{
		OutX = Columns.Starts[Pick.Column];
		OutY = Rows.Starts[Pick.Row];
		return true;
	};
	FPick Fallback;
	int32 FallbackRing = 0;
	for (int32 Ring = 1; Ring <= MaxRings && (FallbackRing == 0 || Ring <= FallbackRing + OtherSideGraceRings); ++Ring)
	{
		FPick Same, Other;
		for (int32 DX = -Ring; DX <= Ring; ++DX)
		{
			// The ring's left and right columns whole, of the columns between them the two ends.
			const int32 StepY = FMath::Abs(DX) == Ring ? 1 : 2 * Ring;
			for (int32 DY = -Ring; DY <= Ring; DY += StepY)
			{
				const int32 Distance = DX * DX + DY * DY;
				const int32 Column = DX + MaxRings;
				const int32 Row = DY + MaxRings;
				FPick& Pick = PreferDX * DX < 0 ? Other : Same;
				if (Distance < Pick.Distance && !Taken[Column * SlotsPerAxis + Row])
				{
					Pick = FPick{Distance, Column, Row};
				}
			}
		}
		if (Same.Distance != MAX_int32)
		{
			return Take(Same);
		}
		if (Other.Distance != MAX_int32 && FallbackRing == 0)
		{
			Fallback = Other;
			FallbackRing = Ring;
		}
	}
	return FallbackRing != 0 && Take(Fallback);
}
} // namespace McpGraphLayout
