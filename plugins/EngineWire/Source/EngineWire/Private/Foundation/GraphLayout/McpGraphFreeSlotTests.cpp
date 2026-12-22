#include "Foundation/GraphLayout/McpGraphNodeExtent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "K2Node_CustomEvent.h"
#include "Math/RandomStream.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

namespace
{
UEdGraph* MakeSlotTestGraph()
{
	UEdGraph* Graph = NewObject<UEdGraph>(GetTransientPackage(), NAME_None, RF_Transient);
	Graph->Schema = UEdGraphSchema_K2::StaticClass();
	return Graph;
}

// A node TitleLength characters wide and Rows pins high.
UEdGraphNode* AddSlotTestNode(UEdGraph* Graph, int32 X, int32 Y, int32 TitleLength, int32 Rows)
{
	UK2Node_CustomEvent* Node = NewObject<UK2Node_CustomEvent>(Graph, NAME_None, RF_Transient);
	Node->CustomFunctionName = FName(*FString::ChrN(TitleLength, TEXT('T')));
	Node->NodePosX = X;
	Node->NodePosY = Y;
	for (int32 Row = 0; Row < Rows; ++Row)
	{
		Node->CreatePin(EGPD_Output, UEdGraphSchema_K2::PC_Int, FName(TEXT("Out"), Row + 1));
	}
	Graph->AddNode(Node, false, false);
	return Node;
}

// The search's contract read slot by slot: CheckGraphNodeOverlap asked for every slot of every ring.
bool FindSlotOneByOne(const UEdGraph* Graph, const FVector2D& From, float W, float H, McpGraphLayout::FNodeWidths& Widths,
	const UEdGraphNode* Ignore, int32 PreferDX, FVector2D& Out)
{
	TArray<McpGraphLayout::FGraphNodeOccupant> Occupants;
	bool bOther = false;
	int32 OtherRing = 0;
	for (int32 Ring = 1; Ring <= 40 && (!bOther || Ring <= OtherRing + 4); ++Ring)
	{
		int32 Best = MAX_int32;
		int32 BestOther = MAX_int32;
		FVector2D OtherSlot = FVector2D::ZeroVector;
		for (int32 DX = -Ring; DX <= Ring; ++DX)
		{
			for (int32 DY = -Ring; DY <= Ring; ++DY)
			{
				int32& Distance = PreferDX * DX < 0 ? BestOther : Best;
				const FVector2D Slot = From + FVector2D(DX, DY) * 48.0;
				if (FMath::Max(FMath::Abs(DX), FMath::Abs(DY)) == Ring && DX * DX + DY * DY < Distance &&
					!McpGraphLayout::CheckGraphNodeOverlap(Graph, Slot.X, Slot.Y, W, H, Widths, Occupants,
						McpGraphLayout::NodeOverlapPadding, Ignore))
				{
					Distance = DX * DX + DY * DY;
					(PreferDX * DX < 0 ? OtherSlot : Out) = Slot;
				}
			}
		}
		if (Best != MAX_int32)
		{
			return true;
		}
		if (BestOther != MAX_int32 && !bOther)
		{
			bOther = true;
			OtherRing = Ring;
			Out = OtherSlot;
		}
	}
	return bOther;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpGraphFreeSlotTest, "EngineWire.Foundation.GraphLayout.FreeSlot",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The slot found is the one the overlap test itself would pick, in empty, crowded and walled-in graphs, for each
// preferred side; the node a caller names as its own is in nobody's way; and a graph with no room says so.
bool FMcpGraphFreeSlotTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FRandomStream Random(20261222);
	int32 Different = 0;
	int32 OtherSide = 0;
	for (int32 Case = 0; Case < 60; ++Case)
	{
		UEdGraph* Graph = MakeSlotTestGraph();
		const int32 Span = Case % 3 == 0 ? 2400 : 900;
		TArray<UEdGraphNode*> Nodes;
		for (int32 At = 0; At < Case; ++At)
		{
			Nodes.Add(AddSlotTestNode(Graph, Random.RandRange(-Span, Span), Random.RandRange(-Span, Span),
				Random.RandRange(3, 60), Random.RandRange(0, 10)));
		}
		for (int32 PreferDX = -1; PreferDX <= 1; ++PreferDX)
		{
			const FVector2D From(Random.RandRange(-400, 400), Random.RandRange(-400, 400));
			const UEdGraphNode* Ignore = Nodes.Num() > 0 && Case % 2 == 0 ? Nodes[Random.RandRange(0, Nodes.Num() - 1)] : nullptr;
			const float Width = 224.0f + 9.0f * Random.RandRange(0, 30);
			const float Height = 48.0f + 28.0f * Random.RandRange(0, 8);
			McpGraphLayout::FNodeWidths Widths;
			FVector2D Expected = FVector2D::ZeroVector;
			float X = 0.0f;
			float Y = 0.0f;
			const bool bExpected = FindSlotOneByOne(Graph, From, Width, Height, Widths, Ignore, PreferDX, Expected);
			const bool bFound = McpGraphLayout::FindNearestFreeSlot(Graph, From.X, From.Y, Width, Height, Widths, Ignore, X, Y, PreferDX);
			Different += bFound != bExpected || (bFound && !FVector2D(X, Y).Equals(Expected)) ? 1 : 0;
			OtherSide += bFound && PreferDX * (X - From.X) < 0.0 ? 1 : 0;
		}
	}
	TestEqual(TEXT("every slot is the one the overlap test picks"), Different, 0);
	TestTrue(TEXT("some had to settle for the side not preferred"), OtherSide > 0);

	UEdGraph* Walled = MakeSlotTestGraph();
	const UEdGraphNode* Wall = AddSlotTestNode(Walled, -4500, -3000, 1000, 220);
	McpGraphLayout::FNodeWidths Widths;
	float X = 7.0f;
	float Y = 7.0f;
	TestFalse(TEXT("a node over every slot leaves none"),
		McpGraphLayout::FindNearestFreeSlot(Walled, 0.0f, 0.0f, 224.0f, 76.0f, Widths, nullptr, X, Y));
	TestTrue(TEXT("and the position is left as it was"), X == 7.0f && Y == 7.0f);
	TestTrue(TEXT("the caller's own node is in nobody's way"),
		McpGraphLayout::FindNearestFreeSlot(Walled, 0.0f, 0.0f, 224.0f, 76.0f, Widths, Wall, X, Y));
	TestTrue(TEXT("the nearest slot is one step off"), X == -48.0f && Y == 0.0f);
	TestFalse(TEXT("no graph has no slot"), McpGraphLayout::FindNearestFreeSlot(nullptr, 0.0f, 0.0f, 224.0f, 76.0f, Widths, nullptr, X, Y));
	return true;
}
#endif
