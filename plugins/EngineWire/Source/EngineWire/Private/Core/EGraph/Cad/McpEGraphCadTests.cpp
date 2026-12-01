// Copyright (c) 2025 EngineWire Contributors

#include "McpEGraphCad.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Math/RandomStream.h"
#include "Misc/AutomationTest.h"

namespace McpEGraphCadTestDetail
{
// A shuffled copy: the decompiler must find the order itself.
TArray<FMcpCadInstance> Shuffled(TArray<FMcpCadInstance> In, int32 Seed)
{
	FRandomStream Stream(Seed);
	for (int32 Index = In.Num() - 1; Index > 0; --Index)
	{
		In.Swap(Index, Stream.RandRange(0, Index));
	}
	return In;
}

FString Ops(const FMcpTerm& Term)
{
	return Term.ToString();
}
} // namespace McpEGraphCadTestDetail

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpEGraphCadPatternsTest, "EngineWire.Core.EGraph.Cad.Patterns",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A row, a grid and a ring of chairs facing their centre, each shuffled, become a map over a closed form.
bool FMcpEGraphCadPatternsTest::RunTest(const FString& Parameters)
{
	using namespace McpEGraphCadTestDetail;
	TArray<FMcpCadInstance> Row;
	for (int32 I = 0; I < 10; ++I)
	{
		Row.Add({TEXT("SM_Crate"), FVector(100.0 * I, 50.0, 0.0), FVector(0.0, 30.0, 0.0), FVector(1.0)});
	}
	FMcpCadResult R = McpCadDecompile(Shuffled(Row, 1));
	TestTrue(FString::Printf(TEXT("a row decompiles (%s)"), *R.Error), R.bOk);
	TestTrue(FString::Printf(TEXT("a row is a map over Tab (%s)"), *Ops(R.Program)), R.Program.ToString().Contains(TEXT("(MapT (Tab 10")));
	TestTrue(FString::Printf(TEXT("smaller (%d -> %d)"), R.SizeBefore, R.SizeAfter), R.SizeAfter * 5 < R.SizeBefore);
	TestTrue(TEXT("exact for an exact row"), R.MaxPositionError < 1e-6 && R.MaxRotationError < 1e-6);

	TArray<FMcpCadInstance> Grid;
	for (int32 I = 0; I < 4; ++I)
	{
		for (int32 J = 0; J < 5; ++J)
		{
			Grid.Add({TEXT("SM_Pillar"), FVector(300.0 * J, 200.0 * I, 10.0), FVector::ZeroVector, FVector(1.0, 1.0, 2.0)});
		}
	}
	R = McpCadDecompile(Shuffled(Grid, 2));
	TestTrue(FString::Printf(TEXT("a grid is Tab2 (%s)"), *Ops(R.Program)), R.bOk && R.Program.ToString().Contains(TEXT("(Tab2 4 5")));
	TestEqual(TEXT("every pillar placed"), R.InstancesOut, 20);

	TArray<FMcpCadInstance> Ring;
	for (int32 I = 0; I < 12; ++I)
	{
		const double Theta = 30.0 * I;
		const FVector At = FVector(1000.0, -500.0, 0.0) + 400.0 * FVector(FMath::Cos(FMath::DegreesToRadians(Theta)), FMath::Sin(FMath::DegreesToRadians(Theta)), 0.0);
		Ring.Add({TEXT("SM_Chair"), At, FVector(0.0, FRotator::NormalizeAxis(Theta + 180.0), 0.0), FVector(1.0)});
	}
	R = McpCadDecompile(Shuffled(Ring, 3));
	TestTrue(FString::Printf(TEXT("a ring is Polar with its yaw a Tab (%s)"), *Ops(R.Program)),
		R.bOk && R.Program.ToString().Contains(TEXT("(Polar 12")) && R.Program.ToString().Contains(TEXT("(MapTR")));
	TestTrue(FString::Printf(TEXT("the ring is within tolerance (%g, %g deg)"), R.MaxPositionError, R.MaxRotationError), R.MaxPositionError <= 0.5 && R.MaxRotationError <= 0.1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpEGraphCadHandPlacedTest, "EngineWire.Core.EGraph.Cad.HandPlaced",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Hand-placed: a fence row with jitter under the tolerance, two meshes, and a few strays that fit nothing.
bool FMcpEGraphCadHandPlacedTest::RunTest(const FString& Parameters)
{
	using namespace McpEGraphCadTestDetail;
	FRandomStream Jitter(7);
	TArray<FMcpCadInstance> Scene;
	for (int32 I = 0; I < 8; ++I)
	{
		Scene.Add({TEXT("SM_Fence"), FVector(250.0 * I + Jitter.FRandRange(-0.2, 0.2), 1200.0 + Jitter.FRandRange(-0.2, 0.2), 0.0), FVector(0.0, 90.0, 0.0), FVector(1.0)});
	}
	Scene.Add({TEXT("SM_Rock"), FVector(13.0, 777.0, 4.0), FVector(3.0, 41.0, 0.0), FVector(1.3)});
	Scene.Add({TEXT("SM_Rock"), FVector(-420.0, 95.0, 2.0), FVector(0.0, 200.0, 5.0), FVector(0.8)});
	Scene.Add({TEXT("SM_Fence"), FVector(5000.0, -3000.0, 0.0), FVector(0.0, 12.0, 0.0), FVector(1.0)});
	const FMcpCadResult R = McpCadDecompile(Shuffled(Scene, 4));
	TestTrue(FString::Printf(TEXT("decompiles (%s)"), *R.Error), R.bOk);
	TestTrue(FString::Printf(TEXT("the fence row is a Tab, the strays stay (%s)"), *Ops(R.Program)), R.Program.ToString().Contains(TEXT("(Tab 8")));
	TestEqual(TEXT("every instance placed"), R.InstancesOut, Scene.Num());
	TestTrue(FString::Printf(TEXT("within the tolerance (%g)"), R.MaxPositionError), R.MaxPositionError <= 0.5);
	TestTrue(FString::Printf(TEXT("smaller (%d -> %d)"), R.SizeBefore, R.SizeAfter), R.SizeAfter < R.SizeBefore);

	// The evaluator reads its own output form back: the input term places the input.
	TArray<FMcpCadInstance> Again;
	FString Error;
	TestTrue(TEXT("the input term evaluates"), McpCadEvaluate(McpCadTerm(Scene), Again, Error) && Again.Num() == Scene.Num());
	TestTrue(TEXT("same first position"), Again.Num() > 0 && Again[0].Position.Equals(Scene[0].Position, 1e-9));
	return true;
}
#endif
