// Copyright (c) 2025 EngineWire Contributors

#include "FlowField/McpFlowField.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpFlowFieldTest, "EngineWire.GameplayAI.FlowField",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
McpFlowField::FGrid FlowGrid(int32 Width, int32 Height)
{
	McpFlowField::FGrid Grid;
	Grid.Width = Width;
	Grid.Height = Height;
	Grid.Cost.Init(1.f, Width * Height);
	return Grid;
}
} // namespace

bool FMcpFlowFieldTest::RunTest(const FString& Parameters)
{
	using namespace McpFlowField;
	{
		// A strip: the eikonal solution along one axis is exact, cost x distance.
		FGrid Grid = FlowGrid(10, 1);
		Grid.Cost[7] = 3.f;
		const FFlow Field = Solve(Grid, {0});
		TestEqual(TEXT("strip: cell 5 arrives at 500"), Field.Arrival[5], 500.0, 1e-9);
		TestEqual(TEXT("strip: slow ground costs three times as much"), Field.Arrival[7] - Field.Arrival[6], 300.0, 1e-9);
		TestEqual(TEXT("strip: each cell steps toward the goal"), Field.Next[5], 4);
		const FProof Proof = Prove(Grid, Field, {0});
		TestEqual(TEXT("strip: every cell reaches the goal"), Proof.Reached, 10);
		TestEqual(TEXT("strip: the walk from the far end is 9 steps"), Proof.LongestWalk, 9);
	}
	{
		// Open ground: distances are Euclidean, not the 8-neighbour octagon (a Dijkstra gives 20 + 20 x 1.414 = 48.3 cells
		// for (30, 20), where the true distance is 36.06).
		FGrid Grid = FlowGrid(61, 61);
		const int32 Centre = 30 * 61 + 30;
		const FFlow Field = Solve(Grid, {Centre});
		TestEqual(TEXT("open: on an axis it is exact"), Field.Arrival[30 * 61 + 60], 3000.0, 1e-6);
		const double Off = Field.Arrival[50 * 61 + 60];  // (30, 20) from the centre
		TestTrue(FString::Printf(TEXT("open: (30, 20) arrives within 5%% of 3606 (got %.1f)"), Off), FMath::Abs(Off - 3605.55) < 0.05 * 3605.55);
		const FVector2f Heading = Field.Direction[30 * 61 + 50];
		TestTrue(TEXT("open: a cell east of the goal heads west"), Heading.X < -0.99f);
		const FProof Proof = Prove(Grid, Field, {Centre});
		TestEqual(TEXT("open: nothing is stuck"), Proof.StuckCount, 0);
		TestEqual(TEXT("open: everything is reached"), Proof.Reached, 61 * 61);
	}
	{
		// A cup open away from the goal: a potential field pulls units into it and holds them; the arrival field walks
		// them out and round.
		FGrid Grid = FlowGrid(40, 40);
		for (int32 I = 10; I <= 30; ++I)
		{
			Grid.Cost[10 * 40 + I] = 0.f;  // the cup's bottom, nearest the goal
			Grid.Cost[I * 40 + 10] = 0.f;  // its sides
			Grid.Cost[I * 40 + 30] = 0.f;
		}
		const int32 Goal = 2 * 40 + 20;
		const FFlow Field = Solve(Grid, {Goal});
		const FProof Proof = Prove(Grid, Field, {Goal});
		TestEqual(TEXT("cup: nothing is stuck"), Proof.StuckCount, 0);
		TestEqual(TEXT("cup: every open cell is reached"), Proof.Reached, Proof.Open);
		TestTrue(TEXT("cup: the inside goes round the rim, farther than the straight line"), Field.Arrival[20 * 40 + 20] > 2600.0);
	}
	{
		// A wall with no gap leaves the far side unreached, and a diagonal gap between two blocked corners is closed.
		FGrid Grid = FlowGrid(10, 10);
		for (int32 X = 0; X < 10; ++X)
		{
			Grid.Cost[5 * 10 + X] = 0.f;
		}
		const FFlow Field = Solve(Grid, {0});
		const FProof Proof = Prove(Grid, Field, {0});
		TestEqual(TEXT("wall: the 40 cells past it are unreached"), Proof.UnreachedCount, 40);
		// The wall's cells, the fringe of the reached side, lead back off it toward the goal's side.
		TestTrue(TEXT("fringe: a wall cell heads back to the reached side"), Field.Direction[5 * 10 + 5].Y < -0.5f);
		TestTrue(TEXT("fringe: and arrives one cell past its neighbour"), Field.Arrival[5 * 10 + 5] < TNumericLimits<double>::Max());
		FGrid Corner = FlowGrid(2, 2);
		Corner.Cost[1] = 0.f;
		Corner.Cost[2] = 0.f;
		const FFlow Cut = Solve(Corner, {0});
		TestTrue(TEXT("corner: no way through two blocked corners"), Cut.Arrival[3] >= TNumericLimits<double>::Max());
	}
	{
		// A ledge: the steps between rows 4 and 5 are cut except at x = 9, so the walk from below goes round by that end.
		FGrid Grid = FlowGrid(10, 10);
		for (int32 X = 0; X < 9; ++X)
		{
			for (int32 Dx = -1; Dx <= 1; ++Dx)
			{
				if (X + Dx >= 0 && X + Dx < 10)
				{
					Grid.CutStep(4 * 10 + X, Dx, 1);
				}
			}
		}
		const FFlow Field = Solve(Grid, {0});
		const FProof Proof = Prove(Grid, Field, {0});
		TestEqual(TEXT("ledge: every cell still reaches the goal"), Proof.Reached, 100);
		TestEqual(TEXT("ledge: nothing is stuck"), Proof.StuckCount, 0);
		TestTrue(TEXT("ledge: the cell under the goal goes round by the far end"), Field.Arrival[5 * 10] > 1500.0);
		for (int32 Cell = 0; Cell < 100; ++Cell)
		{
			const int32 To = Field.Next[Cell];
			if (To != INDEX_NONE && !Grid.Joined(Cell, To % 10 - Cell % 10, To / 10 - Cell / 10))
			{
				AddError(FString::Printf(TEXT("ledge: cell %d steps over the ledge to %d"), Cell, To));
			}
		}
	}
	return true;
}
#endif
