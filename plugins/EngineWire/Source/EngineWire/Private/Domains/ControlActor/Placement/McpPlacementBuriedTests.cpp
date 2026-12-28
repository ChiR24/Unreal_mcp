// Copyright (c) 2025 EngineWire Contributors

#include "Domains/ControlActor/Placement/McpPlacementBuried.h"

#include "Domains/ControlActor/Placement/McpPlacementShapes.h"
#include "Domains/Geometry/McpGeometryHandlers.h"

#if WITH_DEV_AUTOMATION_TESTS && MCP_HAS_FULL_GEOMETRY_SCRIPT
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Misc/AutomationTest.h"
#include "PreviewScene.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPlacementBuriedTest, "EngineWire.ControlActor.Buried",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// How much of a prop a rock encloses, by the triangles both draw.
bool FMcpPlacementBuriedTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    FPreviewScene Preview;
    UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    UStaticMesh* Ball = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
    if (!TestTrue(TEXT("a cube and a ball"), Cube && Ball))
    {
        return false;
    }
    const auto Spawn = [&Preview](UStaticMesh* Mesh, double Scale)
    {
        AStaticMeshActor* Actor = Preview.GetWorld()->SpawnActor<AStaticMeshActor>();
        Actor->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);
        Actor->GetStaticMeshComponent()->SetStaticMesh(Mesh);
        Actor->SetActorScale3D(FVector(Scale));
        return Actor;
    };
    AStaticMeshActor* Rock = Spawn(Ball, 4.0); // a radius of 200
    AStaticMeshActor* Prop = Spawn(Cube, 0.5);
    const auto Share = [&](const FVector& At)
    {
        Prop->SetActorLocation(At);
        return McpPlacement::McpBuriedShare(Prop, Rock, Prop->GetComponentsBoundingBox(true), Rock->GetComponentsBoundingBox(true));
    };
    TestTrue(TEXT("inside the rock"), Share(FVector::ZeroVector) > 0.99);
    const double Half = Share(FVector(200, 0, 0));
    TestTrue(FString::Printf(TEXT("across its surface (%.2f)"), Half), Half > 0.3 && Half < 0.7);
    TestTrue(TEXT("in a corner of its box, outside it"), Share(FVector(170, 170, 0)) < 0.01);
    Rock->SetActorScale3D(FVector(-4, 4, 4));
    TestTrue(TEXT("a mirrored rock encloses it too"), Share(FVector::ZeroVector) > 0.99);
    Rock->GetStaticMeshComponent()->SetVisibility(false);
    TestEqual(TEXT("one that is not drawn does not"), Share(FVector::ZeroVector), -1.0);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPlacementInstancesTest, "EngineWire.ControlActor.AmongInstances",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Stones scattered as the instances of one part: a car between two of them touches none, and one it stands in says how deep.
bool FMcpPlacementInstancesTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpPlacement;
    FPreviewScene Preview;
    UStaticMesh* const Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    const auto Scatter = [&](const TArray<FVector>& Places)
    {
        AActor* const Actor = Preview.GetWorld()->SpawnActor<AActor>();
        UInstancedStaticMeshComponent* const Many = NewObject<UInstancedStaticMeshComponent>(Actor);
        Many->SetStaticMesh(Cube);
        Actor->SetRootComponent(Many);
        Many->RegisterComponent();
        for (const FVector& Place : Places) Many->AddInstance(FTransform(Place));
        Many->UpdateBounds(); // as McpActorPlacementCheck does: the engine leaves the box to the end of the frame
        return Actor;
    };
    AActor* const Stones = Scatter({FVector::ZeroVector, FVector(2000, 0, 0), FVector(1000, 900, 0)});
    AStaticMeshActor* const Car = Preview.GetWorld()->SpawnActor<AStaticMeshActor>();
    Car->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);
    Car->GetStaticMeshComponent()->SetStaticMesh(Cube);
    const auto Depth = [&](AActor* One, AActor* Other) { return McpShellDepth(One, Other, One->GetComponentsBoundingBox(true), Other->GetComponentsBoundingBox(true)); };
    Car->SetActorLocation(FVector(1000, 0, 0));
    TestEqual(TEXT("between them nothing is deep in anything"), Depth(Car, Stones), 0.0);
    TestTrue(TEXT("nor touched"), McpShapesApart(Car, Stones) && McpShapesApart(Stones, Car));
    Car->SetActorLocation(FVector(1960, 0, 0));
    TestEqual(TEXT("in one of them it is as deep as in that one"), Depth(Car, Stones), 60.0, 0.5);
    TestEqual(TEXT("whichever of the two is asked"), Depth(Stones, Car), 60.0, 0.5);
    TestFalse(TEXT("and touches it"), McpShapesApart(Car, Stones));
    AActor* const Tiles = Scatter({FVector(500, 0, 0), FVector(1500, 0, 0)});
    TestTrue(TEXT("two scattered parts are compared as well"), McpShapesApart(Tiles, Stones));
    TestFalse(TEXT("and found where they meet"), McpShapesApart(Scatter({FVector(1000, 850, 0)}), Stones));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreservePlacementLifetime, "EngineWire.Preservation.PlacementLifetime",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The first of two measures is still whole when the second's has emptied the cache of it.
bool FMcpPreservePlacementLifetime::RunTest(const FString&)
{
    using namespace McpPlacement;
    FPreviewScene Preview;
    UWorld* World = Preview.GetWorld();
    AActor* A = World->SpawnActor<AActor>();
    AActor* B = World->SpawnActor<AActor>();
    if (!TestTrue(TEXT("preview actors"), A && B)) return false;
    FMeasureCache Cache;
    const auto First = Measure(A, Cache, 1);
    const auto Second = Measure(B, Cache, 1);
    TestTrue(TEXT("both measurements survive a one-entry cache"), First.IsValid() && Second.IsValid() && First.Get() != Second.Get() && Cache.Num() == 1);
    TestEqual(TEXT("the first is the caller's alone by now"), First.GetSharedReferenceCount(), 1);
    return true;
}
#endif
