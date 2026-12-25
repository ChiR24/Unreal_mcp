// McpPlacementStandsTests.cpp — an actor's placement is judged by what it draws: its trigger, its hidden wall, and an actor that
// draws nothing are no placement to report.

#include "Domains/ControlActor/McpActorSupport.h"
#include "Domains/ControlActor/Placement/Audit/McpChangeWatch.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/BoxComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "PhysicsEngine/BodySetup.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPlacementStandsTest, "EngineWire.ControlActor.PlacementStands",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpPlacementStandsTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
    UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    if (!TestTrue(TEXT("a level and a cube"), World && Cube))
    {
        return false;
    }
    const FVector Place(3.0e6, 3.0e6, 0.0); // far from anything the level holds
    TArray<AActor*> Made;
    ON_SCOPE_EXIT
    {
        for (AActor* Actor : Made)
        {
            World->DestroyActor(Actor);
        }
    };
    const auto Spawn = [&](const FVector& Where)
    {
        AActor* Actor = World->SpawnActor<AActor>();
        USceneComponent* Root = NewObject<USceneComponent>(Actor);
        Actor->SetRootComponent(Root);
        Root->RegisterComponent();
        Actor->SetActorLocation(Place + Where);
        Made.Add(Actor);
        return Actor;
    };
    const auto Add = [](AActor* Actor, UPrimitiveComponent* Part, const FVector& At, const TCHAR* Collision)
    {
        Part->SetupAttachment(Actor->GetRootComponent());
        Part->SetRelativeLocation(At);
        Part->SetCollisionProfileName(Collision);
        Part->RegisterComponent();
    };
    const auto AddCube = [&](AActor* Actor, const FVector& At, const FVector& Size, bool bHidden)
    {
        UStaticMeshComponent* Part = NewObject<UStaticMeshComponent>(Actor);
        Part->SetStaticMesh(Cube);
        Part->SetRelativeScale3D(Size / 100.0);
        Part->SetHiddenInGame(bHidden);
        Add(Actor, Part, At, TEXT("BlockAll"));
    };
    const auto Said = [](AActor* Actor)
    {
        const TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
        McpPlacement::DescribePlacement(Actor, Data);
        FString Warning;
        Data->TryGetStringField(TEXT("placementWarning"), Warning);
        return Warning;
    };

    AddCube(Spawn(FVector(0, 0, -10)), FVector::ZeroVector, FVector(4000, 4000, 20), false); // a floor, its top at 0
    // A quiz on it: 100 wide where it is drawn, in a trigger 1700 tall, with a hidden wall that reaches 600 into the floor.
    AActor* Quiz = Spawn(FVector(0, 0, 50));
    AddCube(Quiz, FVector::ZeroVector, FVector(100, 100, 100), false);
    AddCube(Quiz, FVector(0, 0, -350), FVector(100, 100, 600), true);
    UBoxComponent* Trigger = NewObject<UBoxComponent>(Quiz);
    Trigger->SetBoxExtent(FVector(300, 300, 850));
    Add(Quiz, Trigger, FVector::ZeroVector, TEXT("Trigger"));
    AActor* Crate = Spawn(FVector(200, 0, 25)); // in the trigger
    AddCube(Crate, FVector::ZeroVector, FVector(50, 50, 50), false);
    AActor* Wall = Spawn(FVector(100, 0, 40)); // stops the player, and stands in both and in the floor
    AddCube(Wall, FVector::ZeroVector, FVector(400, 20, 200), true);

    TestEqual(TEXT("what stands right by what it draws"), Said(Quiz), FString());
    TestEqual(TEXT("and what stands in its trigger"), Said(Crate), FString());
    TestEqual(TEXT("an actor that draws nothing has no placement"), Said(Wall), FString());
    Quiz->Modify();
    Quiz->SetActorLocation(Place + FVector(0, 0, 10));
    TestTrue(TEXT("sunk by what it draws, not by its trigger"), Said(Quiz).Contains(TEXT("sunk 40 units")));
    Crate->Modify();
    Crate->SetActorLocation(Place + FVector(50, 0, 25));
    TestTrue(TEXT("in what the quiz draws"), Said(Crate).Contains(TEXT("intersects")));

    // Behind the level, a crate on a meadow without collision, no floor below either: it stands as it is meant to.
    AActor* Meadow = Spawn(FVector(60000, 0, -10));
    AddCube(Meadow, FVector::ZeroVector, FVector(2000, 2000, 20), false);
    Meadow->FindComponentByClass<UStaticMeshComponent>()->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    AActor* Toad = Spawn(FVector(60000, 0, 25));
    AddCube(Toad, FVector::ZeroVector, FVector(50, 50, 50), false);
    TestEqual(TEXT("scenery on scenery is no finding"), Said(Toad), FString());

    // What is drawn and what is collided with differ: a shop's one collision box holds all that stands in its window, and a sea
    // floor collides by its triangles alone, over a floor far below.
    const auto Collides = [&](AActor* Actor, TFunctionRef<void(FKAggregateGeom&)> Shape)
    {
        UStaticMesh* Mesh = DuplicateObject<UStaticMesh>(Cube, GetTransientPackage());
        Mesh->Build(true);
        UBodySetup* Body = Mesh->GetBodySetup();
        Body->CollisionTraceFlag = CTF_UseSimpleAndComplex;
        Body->AggGeom.EmptyElements();
        Shape(Body->AggGeom);
        Body->InvalidatePhysicsData();
        Body->CreatePhysicsMeshes();
        Actor->FindComponentByClass<UStaticMeshComponent>()->SetStaticMesh(Mesh);
    };
    AActor* Shop = Spawn(FVector(120000, 0, -10));
    AddCube(Shop, FVector::ZeroVector, FVector(1000, 1000, 20), false);
    Collides(Shop, [](FKAggregateGeom& Shapes)
    {
        FKBoxElem Box(100.0f, 100.0f, 2000.0f); // 400 tall at the shop's scale
        Box.Center = FVector(0, 0, 950);
        Shapes.BoxElems.Add(Box);
    });
    AActor* InWindow = Spawn(FVector(120000, 0, 50));
    AddCube(InWindow, FVector::ZeroVector, FVector(50, 50, 100), false);
    TestEqual(TEXT("a dummy on the floor of a shop is not sunk in its collision box"), Said(InWindow), FString());
    AActor* Sea = Spawn(FVector(150000, 0, -10));
    AddCube(Sea, FVector::ZeroVector, FVector(2000, 2000, 20), false);
    Collides(Sea, [](FKAggregateGeom&) {});
    AddCube(Spawn(FVector(150000, 0, -310)), FVector::ZeroVector, FVector(2000, 2000, 20), false);
    AActor* Kelp = Spawn(FVector(150000, 0, 25));
    AddCube(Kelp, FVector::ZeroVector, FVector(50, 50, 50), false);
    TestEqual(TEXT("kelp on a sea floor of triangles does not float above the floor below it"), Said(Kelp), FString());
    Kelp->SetActorLocation(Place + FVector(150000, 0, 225));
    TestTrue(TEXT("lifted off it, it does"), Said(Kelp).Contains(TEXT("floating 200 units")));

    // A cloud over no floor, and one over the floor: said where a call puts it, not where one gives it another mesh, unless it hangs
    // by that mesh.
    const auto Watched = [](TFunctionRef<void()> Change)
    {
        const TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
        McpChangeWatch::Begin(TEXT("placement-stands"));
        Change();
        McpChangeWatch::AddWarnings(TEXT("placement-stands"), Result);
        McpChangeWatch::End();
        const TArray<TSharedPtr<FJsonValue>>* Warnings = nullptr;
        FString Of;
        Result->TryGetArrayField(TEXT("warnings"), Warnings);
        for (const TSharedPtr<FJsonValue>& Each : Warnings ? *Warnings : TArray<TSharedPtr<FJsonValue>>())
        {
            Of += Each->AsString().Contains(TEXT("nothing below it")) ? TEXT("n") : Each->AsString().Contains(TEXT("floating")) ? TEXT("f") : TEXT("");
        }
        return Of;
    };
    const auto Shrink = [](AActor* Actor) // a cube of 400 taken for one of 4, its bottom 198 higher (a plane is too thin to be judged)
    {
        UStaticMeshComponent* Part = Actor->FindComponentByClass<UStaticMeshComponent>();
        Part->Modify();
        Part->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/EngineMeshes/s_cube_1cm.s_cube_1cm")));
    };
    AActor* Cloud = Spawn(FVector(90000, 0, 500));
    AddCube(Cloud, FVector::ZeroVector, FVector(400, 400, 400), false);
    AActor* Low = Spawn(FVector(-1000, 0, 500));
    AddCube(Low, FVector::ZeroVector, FVector(400, 400, 400), false);
    AActor* Box = Spawn(FVector(-1500, 0, 200));
    AddCube(Box, FVector::ZeroVector, FVector(400, 400, 400), false);
    TestEqual(TEXT("where it is put"), Watched([&] { Cloud->Modify(); Cloud->SetActorLocation(Place + FVector(90000, 0, 600)); }), FString(TEXT("n")));
    TestEqual(TEXT("and over a floor"), Watched([&] { Low->Modify(); Low->SetActorLocation(Place + FVector(-1000, 0, 600)); }), FString(TEXT("f")));
    TestEqual(TEXT("no word of either for another mesh there"), Watched([&] { Shrink(Cloud); Shrink(Low); }), FString());
    TestTrue(TEXT("which hang there all the same"), Said(Cloud).Contains(TEXT("nothing below it")) && Said(Low).Contains(TEXT("floating 598 units")));
    TestEqual(TEXT("but of a box that stood on the floor and hangs by its new mesh"), Watched([&] { Shrink(Box); }), FString(TEXT("f")));
    return true;
}
#endif
