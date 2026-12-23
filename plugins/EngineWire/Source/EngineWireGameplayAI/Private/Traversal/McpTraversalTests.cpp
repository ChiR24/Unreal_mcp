// Copyright (c) 2025 EngineWire Contributors

#include "Traversal/McpTraversal.h"
#include "Traversal/McpTraversalDesign.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpTraversalTest, "EngineWire.GameplayAI.Traversal.KnownAnswers",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpTraversalTest::RunTest(const FString& Parameters)
{
	using namespace McpTraversal;
	FMoves Moves;
	Moves.JumpCmS = 420.0;
	Moves.GravityCmS2 = 980.0;
	TestEqual(TEXT("apex: v^2 / 2g"), Moves.Apex(), 90.0, 1e-9);
	double Seconds = 0.0;
	TestTrue(TEXT("level: lands"), LandingSeconds(420.0, 0.0, 980.0, Seconds));
	TestEqual(TEXT("level: 2v / g"), Seconds, 840.0 / 980.0, 1e-12);
	TestTrue(TEXT("apex: lands"), LandingSeconds(420.0, 90.0, 980.0, Seconds));
	TestEqual(TEXT("apex: at the top, v / g"), Seconds, 420.0 / 980.0, 1e-12);
	TestFalse(TEXT("over the apex: never"), LandingSeconds(420.0, 90.5, 980.0, Seconds));
	TestFalse(TEXT("no gravity: never"), LandingSeconds(420.0, 0.0, 0.0, Seconds));
	// Down 200 with no jump: sqrt(2 * 200 / 980); and with one, the feet come back to -200 at that time.
	TestTrue(TEXT("drop: lands"), LandingSeconds(0.0, -200.0, 980.0, Seconds));
	TestEqual(TEXT("drop: sqrt(2h / g)"), Seconds, FMath::Sqrt(400.0 / 980.0), 1e-12);
	for (const double Rise : {-350.0, -40.0, 0.0, 30.0, 89.0})
	{
		TestTrue(FString::Printf(TEXT("rise %.0f: lands"), Rise), LandingSeconds(420.0, Rise, 980.0, Seconds));
		TestEqual(FString::Printf(TEXT("rise %.0f: the feet are there"), Rise), 420.0 * Seconds - 0.5 * 980.0 * Seconds * Seconds, Rise, 1e-9);
		TestTrue(FString::Printf(TEXT("rise %.0f: on the way down"), Rise), Seconds >= 420.0 / 980.0 - 1e-12);
	}
	return true;
}

namespace
{
// The editor's own level, far from anything in it.
const FVector TraversalTestOrigin(-4.2e6, 4.2e6, 0.0);

// A box of the engine cube, Size cm, its middle at Center (from the origin).
AActor* TraversalTestBox(UWorld* World, UStaticMesh* Cube, const FVector& Center, const FVector& Size)
{
	AStaticMeshActor* Actor = World->SpawnActor<AStaticMeshActor>(TraversalTestOrigin + Center, FRotator::ZeroRotator);
	Actor->GetStaticMeshComponent()->SetStaticMesh(Cube);
	Actor->SetActorScale3D(Size / 100.0);
	return Actor;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpTraversalThinLedgeTest, "EngineWire.GameplayAI.Traversal.ThinLedge",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A ledge a centimetre thin at the very height of a pillar's top, over its footprint, is in the pillar's way: the
// first pillar is refused there, and a hop that drew its pillar there draws another.
bool FMcpTraversalThinLedgeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpTraversal;
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	UWorld* World = McpHandlerUtils::GetEditorWorld();
	if (!TestNotNull(TEXT("engine cube"), Cube) || !TestNotNull(TEXT("a test world"), World))
	{
		return false;
	}
	AActor* Ground = TraversalTestBox(World, Cube, FVector(0.0, 0.0, -10.0), FVector(2000.0, 2000.0, 20.0));
	FCourseSpec Spec;
	Spec.Start = TraversalTestOrigin;
	Spec.StartHeightCm = 300.0;
	Spec.Hops = 1;
	TArray<FPillar> First, Again;
	FString Error;
	const bool bFirst = Design(World, FMoves(), Spec, First, Error);
	if (TestTrue(TEXT("a course of one hop over open ground"), bFirst && First.Num() == 2))
	{
		AActor* HopLedge = TraversalTestBox(World, Cube, First[1].Top - TraversalTestOrigin + FVector(20.0, 20.0, 0.0), FVector(40.0, 40.0, 1.0));
		const bool bAgain = Design(World, FMoves(), Spec, Again, Error);
		TestTrue(TEXT("the hop's pillar is drawn again clear of a ledge at its top"), !bAgain || !Again[1].Top.Equals(First[1].Top, 1.0));
		World->DestroyActor(HopLedge);
	}
	AActor* Ledge = TraversalTestBox(World, Cube, FVector(20.0, 20.0, 300.0), FVector(40.0, 40.0, 1.0));
	Ledge->SetActorLabel(TEXT("ThinLedge"));
	Spec.Hops = 0;
	TestFalse(TEXT("no first pillar through a ledge at its top"), Design(World, FMoves(), Spec, First, Error));
	TestTrue(TEXT("the ledge is named"), Error.Contains(TEXT("ThinLedge")));
	World->DestroyActor(Ledge);
	World->DestroyActor(Ground);
	return true;
}
#endif
