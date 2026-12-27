// McpMotionPassesTests.cpp — what a measured body went through: a surface it skipped in one step longer than itself, told apart
// from one it was already in, and from a place it was put; and what a body that does not move stands against.

#include "Domains/ControlActor/Motion/McpMotionPoints.h"
#include "Domains/ControlActor/Placement/McpPlacementMount.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/SphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Foundation/McpCapabilityPrincipal.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMotionPassesTest, "EngineWire.ControlActor.MotionPasses",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpMotionPassesTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
    UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    AStaticMeshActor* Wall = World ? World->SpawnActor<AStaticMeshActor>() : nullptr;
    AActor* Ball = World ? World->SpawnActor<AActor>() : nullptr;
    if (!TestTrue(TEXT("a wall and a ball"), Cube && Wall && Ball))
    {
        return false;
    }
    // A wall 10 cm thick, its faces at x -5 and 5.
    const FVector Place(0.0, 0.0, 410000.0);
    Wall->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);
    Wall->GetStaticMeshComponent()->SetStaticMesh(Cube);
    Wall->SetActorScale3D(FVector(0.1, 5.0, 5.0));
    Wall->SetActorLocation(Place);
    USphereComponent* Round = NewObject<USphereComponent>(Ball);
    Round->SetCollisionProfileName(TEXT("PhysicsActor"));
    Ball->SetRootComponent(Round);
    Round->RegisterComponent();
    // The ball at each x of Along, a sixtieth of a second apart, with a velocity of Pace until the last, where it has stopped;
    // what is said of it.
    const auto Passes = [&](float Radius, const TArray<double>& Along, double Pace)
    {
        FMcpMotionPasses Run;
        Round->SetSphereRadius(Radius);
        for (int32 At = 0; At < Along.Num(); ++At)
        {
            Ball->SetActorLocation(Place + FVector(Along[At], 0.0, 0.0));
            Round->ComponentVelocity = FVector(At + 1 < Along.Num() ? Pace : 0.0, 0.0, 0.0);
            McpTrackMotionPasses(Run, Ball);
            Run.FromTime -= 1.0 / 60.0; // the editor's world keeps no time
        }
        return Run.Warning;
    };
    TestTrue(TEXT("a small ball skips the wall in one step: its speed"), Passes(10.0f, {-20.0, 20.0}, 2400.0).Contains(TEXT("continuous collision")));
    TestTrue(TEXT("a wide one whose middle creeps into it: no sweep"), Passes(34.0f, {-7.0, -2.0}, 300.0).Contains(TEXT("without a sweep")));
    TestTrue(TEXT("one moved by setting its place, with no velocity to tell: the same"), Passes(34.0f, {-27.0, -17.0, -7.0, 3.0}, 0.0).Contains(TEXT("without a sweep")));
    TestEqual(TEXT("one put on its other side went through nothing"), Passes(10.0f, {-20.0, 20.0}, 0.0), FString());
    TestEqual(TEXT("nor did one that stops short of it"), Passes(10.0f, {-50.0, -16.0}, 2040.0), FString());
    // A pawn that did not move at its keys may stand at a wall, drawn or not.
    Ball->SetActorLocation(Place + FVector(-40.0, 0.0, 0.0));
    Round->SetSphereRadius(34.0f);
    const FString Drawn = McpStandsAgainst(*Ball);
    TestTrue(FString::Printf(TEXT("the wall a unit away is named with its side (%s)"), *Drawn), Drawn.Contains(TEXT("on its +X side")) && !Drawn.Contains(TEXT(", ")));
    {
        FMcpCapabilityPrincipal Caller;
        Caller.AllowedPathPrefixes = {TEXT("/Game/UnrelatedMotionTestMap")};
        const McpCapabilityPrincipal::FActiveRequestScope Scope(&Caller);
        TestTrue(TEXT("a wall outside the caller's maps is not described"), McpStandsAgainst(*Ball).IsEmpty());
    }
    Ball->SetActorLocation(Place + FVector(-38.0, 0.0, 0.0));
    const FString Within = McpStandsAgainst(*Ball);
    TestTrue(FString::Printf(TEXT("one it is a unit into on that side alone (%s)"), *Within), Within.Contains(TEXT("on its +X side")) && !Within.Contains(TEXT("on its -X side")) && !Within.Contains(TEXT("Y side")));
    TestFalse(TEXT("one that is seen is not told to draw nothing"), Within.Contains(TEXT("draws nothing")));
    Wall->SetActorHiddenInGame(true);
    TestTrue(TEXT("one that draws nothing is told as such"), McpStandsAgainst(*Ball).Contains(TEXT("which draws nothing")));
    // A shape around what one sees is no invisible wall, whichever of the two is met.
    TestTrue(TEXT("a shape alone draws nothing"), McpPlacement::DrawsNothing(*Round, Round->GetComponentLocation() + FVector(34.0, 0.0, 0.0)));
    UStaticMeshComponent* Seen = NewObject<UStaticMeshComponent>(Ball);
    Seen->SetupAttachment(Round);
    Seen->RegisterComponent();
    TestTrue(TEXT("nor does a mesh component without a mesh"), McpPlacement::DrawsNothing(*Round, Round->GetComponentLocation() + FVector(34.0, 0.0, 0.0)));
    Seen->SetStaticMesh(Cube);
    Seen->SetRelativeScale3D(FVector(0.2));
    TestFalse(TEXT("one around a mesh is what one sees"), McpPlacement::DrawsNothing(*Round, Round->GetComponentLocation() + FVector(34.0, 0.0, 0.0)));
    Ball->SetActorLocation(Place + FVector(-60.0, 0.0, 0.0));
    TestEqual(TEXT("one further off is not"), McpStandsAgainst(*Ball), FString());
    Ball->Destroy();
    Wall->Destroy();
    return true;
}
#endif
