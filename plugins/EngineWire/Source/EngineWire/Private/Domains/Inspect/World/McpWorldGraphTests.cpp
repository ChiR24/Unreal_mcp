// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Inspect/World/McpWorldGraph.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Editor.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

namespace
{
// The editor's own level, far from anything in it (past the template sky sphere): the graph files only actors with a place in a level.
const FVector WorldGraphTestOrigin(4.0e6, 4.0e6, 0.0);

AStaticMeshActor* SpawnBox(UWorld* World, UStaticMesh* Cube, const FVector& Where, const FVector& Scale)
{
    FActorSpawnParameters Params;
    AStaticMeshActor* Actor = World->SpawnActor<AStaticMeshActor>(WorldGraphTestOrigin + Where, FRotator::ZeroRotator, Params);
    Actor->GetStaticMeshComponent()->SetStaticMesh(Cube);
    Actor->SetActorScale3D(Scale);
    Actor->GetStaticMeshComponent()->UpdateBounds();
    return Actor;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpWorldGraphObjectsTest, "EngineWire.Inspect.WorldGraph.Objects",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpWorldGraphObjectsTest::RunTest(const FString&)
{
    using namespace McpWorldGraph;
    UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    if (!TestNotNull(TEXT("engine cube"), Cube) || !TestNotNull(TEXT("a test world"), World))
    {
        return false;
    }
    // The engine cube is 100 cm on a side, centred on its origin: a table 100 cm tall, a cup on it, a chair 3 m off.
    AStaticMeshActor* Table = SpawnBox(World, Cube, FVector(0, 0, 50), FVector(2, 1, 1));
    AStaticMeshActor* Cup = SpawnBox(World, Cube, FVector(20, 0, 110), FVector(0.2, 0.2, 0.2));
    AStaticMeshActor* Chair = SpawnBox(World, Cube, FVector(300, 0, 50), FVector(0.5, 0.5, 1));
    // 2,000 more boxes spread over a square kilometre: the questions must not have to read them.
    TArray<AActor*> Made{Table, Cup, Chair};
    for (int32 I = 0; I < 2000; ++I)
    {
        Made.Add(SpawnBox(World, Cube, FVector(2000 + (I % 45) * 2000.0, 2000 + (I / 45) * 2000.0, 50), FVector(1)));
    }
    FGraph& Graph = FGraph::For(World);
    TestTrue(TEXT("every box filed"), Graph.Stats.Added >= 2003);

    const TArray<TPair<int32, double>> Nearest = Graph.Near(Table->GetActorLocation(), -1.0, 3, [](const FObject&) { return true; });
    TestEqual(TEXT("three nearest asked, three given"), Nearest.Num(), 3);
    TestTrue(TEXT("the cup, inside the table's reach, before the chair"),
             Nearest.Num() == 3 && Graph.Objects[Nearest[0].Key].Actor == Table && Graph.Objects[Nearest[1].Key].Actor == Cup &&
             Graph.Objects[Nearest[2].Key].Actor == Chair);
    const TArray<TPair<int32, double>> Within = Graph.Near(WorldGraphTestOrigin + FVector(0, 0, 50), 150.0, 100, [](const FObject&) { return true; });
    TestEqual(TEXT("within 150 cm: the table and the cup only"), Within.Num(), 2);

    TArray<int32> OnTop, Inside;
    int32 Support = INDEX_NONE;
    Graph.Contacts(Graph.FindActor(Table), OnTop, Support, Inside);
    TestTrue(TEXT("the cup rests on the table"), OnTop.Num() == 1 && Graph.Objects[OnTop[0]].Actor == Cup);
    Graph.Contacts(Graph.FindActor(Cup), OnTop, Support, Inside);
    TestTrue(TEXT("the table holds the cup up"), Support != INDEX_NONE && Graph.Objects[Support].Actor == Table);

    // Moved without telling anyone: the next sweep finds it and files it anew.
    Chair->SetActorLocation(WorldGraphTestOrigin + FVector(-500, 0, 50));
    FGraph::For(World);
    TestEqual(TEXT("one actor moved"), Graph.Stats.Moved, 1);
    const TArray<TPair<int32, double>> After = Graph.Near(WorldGraphTestOrigin + FVector(-500, 0, 50), 10.0, 5, [](const FObject&) { return true; });
    TestTrue(TEXT("the chair is found where it went"), After.Num() == 1 && Graph.Objects[After[0].Key].Actor == Chair);

    // A box that changed while the root stayed put (a new mesh on the same root): filed anew, found where it reaches now.
    UStaticMesh* Plane = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane"));
    if (TestNotNull(TEXT("engine plane"), Plane))
    {
        Chair->GetStaticMeshComponent()->SetStaticMesh(Plane);
        Chair->GetStaticMeshComponent()->UpdateBounds();
        FGraph::For(World);
        TestEqual(TEXT("a new mesh on an unmoved root is a change"), Graph.Stats.Moved, 1);
        const int32 ChairIndex = Graph.FindActor(Chair);
        TestTrue(TEXT("filed with the flat box it has now"), ChairIndex != INDEX_NONE && Graph.Objects[ChairIndex].Box.GetSize().Z < 10.0);
    }
    // A child moved under an unmoved root widens the actor's box.
    UStaticMeshComponent* Leg = NewObject<UStaticMeshComponent>(Table);
    Leg->SetMobility(EComponentMobility::Movable);
    Leg->SetStaticMesh(Cube);
    Leg->SetupAttachment(Table->GetRootComponent());
    Leg->RegisterComponent();
    FGraph::For(World);
    Leg->SetWorldLocation(WorldGraphTestOrigin + FVector(0, 0, -1000));
    FGraph::For(World);
    TestEqual(TEXT("a child moved is a change of its actor"), Graph.Stats.Moved, 1);
    const int32 TableIndex = Graph.FindActor(Table);
    TestTrue(TEXT("the table's box reaches down to the moved child"),
             TableIndex != INDEX_NONE && Graph.Objects[TableIndex].Box.Min.Z < WorldGraphTestOrigin.Z - 900.0);

    // A static mesh shapes the rooms (a floor, a wall, a roof); one the game moves does not.
    TestTrue(TEXT("a static box shapes the rooms"), ShapesSpaces(*Table));
    Chair->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);
    TestFalse(TEXT("a movable one does not"), ShapesSpaces(*Chair));
    TestTrue(TEXT("rooms never built are stale"), Graph.SpacesStale());

    World->DestroyActor(Cup);
    FGraph::For(World);
    TestEqual(TEXT("one actor gone"), Graph.Stats.Removed, 1);
    TestTrue(TEXT("a quiet sweep re-reads nothing"), (FGraph::For(World), Graph.Stats.Moved == 0 && Graph.Stats.Added == 0));

    for (AActor* Actor : Made)
    {
        if (IsValid(Actor))
        {
            World->DestroyActor(Actor);
        }
    }
    FGraph::ForgetAll();
    return true;
}
#endif
