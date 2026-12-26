// Copyright (c) 2025 EngineWire Contributors

#include "Domains/ControlActor/Placement/McpPlacementBuried.h"

#include "Domains/Geometry/McpGeometryHandlers.h"

#if WITH_DEV_AUTOMATION_TESTS && MCP_HAS_FULL_GEOMETRY_SCRIPT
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
