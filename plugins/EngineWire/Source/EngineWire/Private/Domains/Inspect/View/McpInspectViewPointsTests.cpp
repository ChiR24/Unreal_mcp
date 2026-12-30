// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Inspect/View/McpInspectViewIds.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/StaticMeshComponent.h"
#include "Domains/Perception/McpPerception.h"
#include "EditorViewportClient.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "PreviewScene.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpViewPointMaterialTest, "EngineWire.Inspect.ViewPointMaterial",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A spot of the picture says which of the materials of the actor drawn there it shows, and whether no light shades it, whatever
// stands before that actor. A spot on the background says neither.
bool FMcpViewPointMaterialTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    FPreviewScene Preview;
    const auto Cube = [&Preview](double X)
    {
        AStaticMeshActor* const Actor = Preview.GetWorld()->SpawnActor<AStaticMeshActor>();
        Actor->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);
        Actor->GetStaticMeshComponent()->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
        Actor->SetActorLocation(FVector(X, 0.0, 0.0));
        return Actor;
    };
    AStaticMeshActor* const Wall = Cube(0.0);
    Cube(-200.0);
    FEditorViewportClient Client(nullptr, &Preview);
    Client.SetViewLocation(FVector(-500.0, 3.0, 7.0));
    Client.SetViewRotation(FRotator::ZeroRotator);
    Client.ViewFOV = 90.0f;

    const FIntPoint Size(100, 50);
    const FColor OnWall(0, 0, 1), OnNothing(0, 0, 2);
    TArray<FColor> Ids;
    for (int32 Pixel = 0; Pixel < Size.X * Size.Y; ++Pixel)
    {
        Ids.Add(Pixel % Size.X < 80 ? OnWall : OnNothing);
    }
    TMap<uint32, McpInspectHandlers::FMcpViewProxy> Proxies;
    Proxies.Add(McpInspectHandlers::McpViewIdKey(OnWall), {McpInspectHandlers::EMcpViewKind::Actor, Wall});
    Proxies.Add(McpInspectHandlers::McpViewIdKey(OnNothing), {});
    TArray<TSharedPtr<FJsonValue>> Points;
    for (const double X : {0.5, 0.9})
    {
        const TSharedPtr<FJsonObject> Point = MakeShared<FJsonObject>();
        Point->SetNumberField(TEXT("x"), X);
        Point->SetNumberField(TEXT("y"), 0.5);
        Points.Add(MakeShared<FJsonValueObject>(Point));
    }
    const auto Ask = [&](int32 At)
    {
        TArray<TSharedPtr<FJsonValue>> Rows;
        FString Error;
        McpInspectHandlers::McpDescribeViewPoints(Client, Size, Ids, Proxies, Points, 0, Rows, Error);
        const TSharedPtr<FJsonObject> Row = Rows.IsValidIndex(At) ? Rows[At]->AsObject() : MakeShared<FJsonObject>();
        FString Material, Part;
        double Slot = -1.0;
        bool bUnlit = false;
        Row->TryGetStringField(TEXT("material"), Material);
        Row->TryGetStringField(TEXT("componentName"), Part);
        Row->TryGetNumberField(TEXT("slot"), Slot);
        Row->TryGetBoolField(TEXT("unlit"), bUnlit);
        return FString::Printf(TEXT("%s %d %s%s"), *FPaths::GetExtension(Material), int32(Slot), *Part, bUnlit ? TEXT(" unlit") : TEXT(""));
    };
    UStaticMeshComponent& Mesh = *Wall->GetStaticMeshComponent();
    TestEqual(TEXT("the material of the actor drawn there"), Ask(0), Mesh.GetMaterial(0)->GetName() + TEXT(" 0 ") + Mesh.GetName());
    TestEqual(TEXT("none on the background"), Ask(1), FString(TEXT(" -1 ")));
    TestEqual(TEXT("a lit one"), McpPerception::UnlitMaterials(*Wall), FIntPoint(0, 1));
    Mesh.SetMaterial(0, LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/EngineMaterials/EmissiveMeshMaterial.EmissiveMeshMaterial")));
    TestEqual(TEXT("and that no light shades it"), Ask(0), TEXT("EmissiveMeshMaterial 0 ") + Mesh.GetName() + TEXT(" unlit"));
    TestEqual(TEXT("one of one"), McpPerception::UnlitMaterials(*Wall), FIntPoint(1, 1));
    return true;
}
#endif
