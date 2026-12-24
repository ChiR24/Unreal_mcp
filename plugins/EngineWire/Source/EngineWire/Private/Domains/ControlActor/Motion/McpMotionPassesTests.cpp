// McpMotionPassesTests.cpp — what a measured body went through: a surface it skipped in one step longer than itself, told apart
// from one it was already in, and from a place it was put.

#include "Domains/ControlActor/Motion/McpMotionPoints.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/SphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"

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
    Ball->Destroy();
    Wall->Destroy();
    return true;
}
#endif
