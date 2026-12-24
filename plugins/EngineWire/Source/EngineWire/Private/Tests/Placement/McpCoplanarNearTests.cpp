// Copyright (c) 2025 EngineWire Contributors

#include "Domains/ControlActor/Placement/Coplanar/McpCoplanarFaces.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Domains/ControlActor/McpActorSupport.h"
#include "Domains/ControlActor/Placement/Audit/McpChangeWatch.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpCoplanarNearTest, "EngineWire.ControlActor.CoplanarNear",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
constexpr int32 NearTestSide = 20;
constexpr double NearTestStep = 90.0; // each cube overlaps its neighbours, so the field is full of pairs nobody asked about

// The pairs that touch Moved, in words: which faces meet and how much they share.
TArray<FString> NearTestPairs(const TArray<McpCoplanar::FMcpCoplanarPiece>& Pieces, const AActor* Moved)
{
    TArray<FString> Out;
    for (const McpCoplanar::FMcpCoplanarPair& Pair : McpCoplanar::FindPairs(Pieces, false))
    {
        if (Pieces[Pair.Piece].Actor == Moved || Pieces[Pair.Other].Actor == Moved)
        {
            Out.Add(FString::Printf(TEXT("%d.%d on %d.%d, %.2f x %.2f"), Pair.Piece, Pair.Face, Pair.Other, Pair.OtherFace, Pair.OverlapU, Pair.OverlapV));
        }
    }
    Out.Sort();
    return Out;
}
} // namespace

// A moved actor is compared with what stands at its meshes. One with a part that reaches across the level (a character's
// trail, from where it stood to where the call put it) had every piece of the level read and compared with every other:
// two minutes for one move among 30,000 instances. The pairs it is in are the ones a search of the whole level finds.
bool FMcpCoplanarNearTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpCoplanar;
    UWorld* World = UWorld::CreateWorld(EWorldType::Editor, false, MakeUniqueObjectName(GetTransientPackage(), UWorld::StaticClass(), TEXT("CoplanarNear")), nullptr, true);
    UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    if (!TestNotNull(TEXT("a world"), World) || !TestNotNull(TEXT("the engine's cube"), Cube))
    {
        return false;
    }
    World->GetOutermost()->SetFlags(RF_Transient);
    FMcpRegionCache First, Second;
    const TArray<McpPlanar::FRegion>* Grouped = &MeshRegions(Cube, First);
    TestEqual(TEXT("the cube has its six sides"), Grouped->Num(), 6);
    TestTrue(TEXT("a mesh with a build key is grouped once for all calls"), Grouped == &MeshRegions(Cube, Second));
    FMcpRegionCache Full;
    for (const TCHAR* Shape : {TEXT("/Engine/BasicShapes/Cylinder.Cylinder"), TEXT("/Engine/BasicShapes/Cone.Cone"), TEXT("/Engine/BasicShapes/Cylinder.Cylinder")})
    {
        MeshRegions(LoadObject<UStaticMesh>(nullptr, Shape), Full, 1);
    }
    TestEqual(TEXT("a full store is emptied once a call, which then keeps the next mesh itself"), Full.Num(), 2);
    AActor* Field = World->SpawnActor<AActor>();
    UInstancedStaticMeshComponent* Cubes = NewObject<UInstancedStaticMeshComponent>(Field);
    Cubes->SetStaticMesh(Cube);
    Field->SetRootComponent(Cubes);
    Cubes->RegisterComponent();
    for (int32 Index = 0; Index < NearTestSide * NearTestSide; ++Index)
    {
        Cubes->AddInstance(FTransform(FVector(Index % NearTestSide * NearTestStep, Index / NearTestSide * NearTestStep, 0.0)));
    }
    Cubes->UpdateBounds(); // no frame ends here to do it
    const auto Reach = [](AActor& Actor)
    {
        USphereComponent* Trail = NewObject<USphereComponent>(&Actor);
        Trail->SetSphereRadius(50000.0f);
        Actor.GetRootComponent() ? Trail->SetupAttachment(Actor.GetRootComponent()) : (void)Actor.SetRootComponent(Trail);
        Trail->RegisterComponent();
    };
    AStaticMeshActor* Moved = World->SpawnActor<AStaticMeshActor>(FVector(5.0 * NearTestStep + 20.0, 5.0 * NearTestStep, 0.0), FRotator::ZeroRotator);
    Moved->SetMobility(EComponentMobility::Movable);
    Moved->GetStaticMeshComponent()->SetStaticMesh(Cube);
    Reach(*Moved);
    AActor* Bare = World->SpawnActor<AActor>();
    Reach(*Bare);

    TArray<AActor*> Focus = {Moved};
    const TArray<FMcpCoplanarPiece> Close = CollectPieces(World, FString(), &Focus);
    const int32 Read = Close.Num();
    TestTrue(FString::Printf(TEXT("the moved cube and its neighbours are read (%d pieces)"), Read), Read > 4 && Read <= 13);
    TestTrue(TEXT("the moved one first, though it stands last in the level"), Read > 0 && Close[0].Actor == Moved);
    TArray<FMcpCoplanarPiece> Pieces = CollectPieces(World, FString());
    TestEqual(TEXT("without a focus every piece is"), Pieces.Num(), NearTestSide * NearTestSide + 1);
    const TArray<FString> Whole = NearTestPairs(Pieces, Moved);
    for (FMcpCoplanarPiece& Piece : Pieces)
    {
        Piece.bNamed = Piece.Actor == Moved;
    }
    TestTrue(FString::Printf(TEXT("it shares planes with its neighbours (%d pairs)"), Whole.Num()), Whole.Num() > 8);
    TestEqual(TEXT("asked about alone, it is in the same pairs"), FString::Join(NearTestPairs(Pieces, Moved), TEXT("\n")), FString::Join(Whole, TEXT("\n")));
    TestEqual(TEXT("and in no others"), FindPairs(Pieces, false).Num(), Whole.Num());
    Focus = {Bare};
    TestEqual(TEXT("an actor that draws no mesh is compared with nothing"), CollectPieces(World, FString(), &Focus).Num(), 0);

    for (const bool bPlay : {false, true})
    {
        World->WorldType = bPlay ? EWorldType::PIE : EWorldType::Editor;
        const TSharedPtr<FJsonObject> Reply = MakeShared<FJsonObject>();
        McpDescribeActorPlacement(TEXT("CoplanarNear"), Moved, Reply);
        TestEqual(bPlay ? TEXT("a move in a running game is not judged") : TEXT("a move in the editor's level is"), Reply->HasField(TEXT("coplanarFaces")), !bPlay);
        const TMap<AActor*, TSharedPtr<FJsonObject>> Rows = {{Moved, MakeShared<FJsonObject>()}};
        TestEqual(TEXT("nor is one of several"), AddCoplanarToRows(Rows, Reply) > 0, !bPlay);
    }
    World->WorldType = EWorldType::Editor;
    AActor* Pair = World->SpawnActor<AActor>();
    UInstancedStaticMeshComponent* Seats = NewObject<UInstancedStaticMeshComponent>(Pair, TEXT("Seats"));
    Seats->SetStaticMesh(Cube);
    Pair->SetRootComponent(Seats);
    Seats->RegisterComponent();
    Seats->AddInstance(FTransform(FVector(0.0, 0.0, 90000.0)));
    Seats->AddInstance(FTransform(FVector(NearTestStep, 0.0, 90000.0)));
    Seats->UpdateBounds();
    const TMap<AActor*, TSharedPtr<FJsonObject>> Own = {{Pair, MakeShared<FJsonObject>()}};
    AddCoplanarToRows(Own, MakeShared<FJsonObject>());
    FString Said;
    Own[Pair]->TryGetStringField(TEXT("placementWarning"), Said);
    TestTrue(FString::Printf(TEXT("two parts of one actor are named by part (%s)"), *Said), Said.Contains(TEXT("of Seats instance ")) && Said.Contains(TEXT("its own Seats instance ")));
    Pair->Destroy();

    // A wall of a thousand round pieces, each of two hundred flat faces, under a sky dome whose box holds all of them: of each
    // piece only the faces that reach the next one are read, or such a wall alone took longer than a call may.
    UStaticMesh* Ball = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
    if (TestNotNull(TEXT("the engine's sphere"), Ball))
    {
        const int32 CubePairs = FindPairs(CollectPieces(World, FString()), false).Num();
        AActor* Wall = World->SpawnActor<AActor>();
        UInstancedStaticMeshComponent* Balls = NewObject<UInstancedStaticMeshComponent>(Wall);
        Balls->SetStaticMesh(Ball);
        Wall->SetRootComponent(Balls);
        Balls->RegisterComponent();
        for (int32 Index = 0; Index < 1000; ++Index)
        {
            Balls->AddInstance(FTransform(FVector(Index % 40 * 100.0, 5000.0, Index / 40 * 100.0)));
        }
        Balls->UpdateBounds();
        AStaticMeshActor* Dome = World->SpawnActor<AStaticMeshActor>();
        Dome->SetMobility(EComponentMobility::Movable);
        Dome->GetStaticMeshComponent()->SetStaticMesh(Ball);
        Dome->SetActorScale3D(FVector(2000.0));
        const double Start = FPlatformTime::Seconds();
        int32 Standing = 0, Faces = 0;
        const TArray<FMcpCoplanarPiece> Level = CollectPieces(World, FString());
        for (const FMcpCoplanarPiece& Piece : Level)
        {
            Standing += Piece.Actor == Wall ? 1 : 0;
            Faces += Piece.Actor == Wall ? Piece.Faces.Num() : 0;
        }
        const int32 Pairs = FindPairs(Level, false).Num();
        TestTrue(FString::Printf(TEXT("of %d of its pieces %d faces are read (%.2f s with the search, %d pairs)"), Standing, Faces, FPlatformTime::Seconds() - Start, Pairs),
                 Standing > 0 && Faces < 40 * 1000);
        TestEqual(TEXT("and the cubes beside it are in the pairs they were in"), Pairs, CubePairs);
        Wall->Destroy();
        Dome->Destroy();
    }

    // Out of time it ends, and says so.
    FMcpCoplanarLimit Spent(-1.0);
    TestEqual(TEXT("out of time no more pieces are read"), CollectPieces(World, FString(), nullptr, nullptr, &Spent).Num(), 0);
    TestEqual(TEXT("nor any compared"), FindPairs(Pieces, false, &Spent).Num(), 0);
    const TSharedPtr<FJsonObject> Late = MakeShared<FJsonObject>();
    AddCoplanarToRows({{Moved, MakeShared<FJsonObject>()}}, Late, -1.0);
    TestTrue(TEXT("and the reply tells it"), Spent.bOver && Late->HasField(TEXT("warnings")));

    // What a call moved is judged; what the opening of a level made anew is not.
    for (const bool bOpened : {false, true})
    {
        McpChangeWatch::Begin(TEXT("CoplanarNear"));
        Moved->Modify();
        Moved->AddActorWorldOffset(FVector(0.0, 1.0, 0.0));
        if (bOpened)
        {
            FEditorDelegates::OnMapOpened.Broadcast(FString(), true);
        }
        const TSharedPtr<FJsonObject> Reply = MakeShared<FJsonObject>();
        McpChangeWatch::AddWarnings(TEXT("CoplanarNear"), Reply);
        McpChangeWatch::End();
        TestEqual(bOpened ? TEXT("an opened level is no change of the call") : TEXT("a moved actor is judged"), Reply->HasField(TEXT("warnings")), !bOpened);
    }

    World->DestroyWorld(false);
    return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
