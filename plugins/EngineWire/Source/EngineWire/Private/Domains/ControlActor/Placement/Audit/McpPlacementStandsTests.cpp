// McpPlacementStandsTests.cpp — an actor's placement is judged by what it draws: its trigger, its hidden wall, and an actor that
// draws nothing are no placement to report.

#include "Domains/ControlActor/McpActorSupport.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/BoxComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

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
    return true;
}
#endif
