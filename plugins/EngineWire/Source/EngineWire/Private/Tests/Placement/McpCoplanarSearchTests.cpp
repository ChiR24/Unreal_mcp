// Copyright (c) 2025 EngineWire Contributors

#include "Domains/ControlActor/Placement/Coplanar/McpCoplanarFaces.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Math/RandomStream.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpCoplanarSearchTest, "EngineWire.ControlActor.CoplanarSearch",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
constexpr int32 SearchTestBoxes = 150;
constexpr int32 SearchTestSide = 100; // a floor of 100 x 100 balls

// A pair in words, the lower piece first.
FString SearchTestPair(int32 P, int32 FaceP, int32 Q, int32 FaceQ, double Area)
{
    return P < Q ? FString::Printf(TEXT("%d.%d on %d.%d, %.1f"), P, FaceP, Q, FaceQ, Area)
                 : FString::Printf(TEXT("%d.%d on %d.%d, %.1f"), Q, FaceQ, P, FaceP, Area);
}

// What comparing every face with every other finds, of which a named piece is one; the largest of each two alone with bBestOnly.
FString SearchTestAll(const TArray<McpCoplanar::FMcpCoplanarPiece>& Pieces, bool bBestOnly, int32& OutCount)
{
    TArray<FString> Out;
    for (int32 P = 0; P < Pieces.Num(); ++P)
    {
        for (int32 Q = P + 1; Q < Pieces.Num(); ++Q)
        {
            FString Best;
            double BestArea = 0.0;
            for (int32 FaceP = 0; FaceP < Pieces[P].Faces.Num(); ++FaceP)
            {
                for (int32 FaceQ = 0; FaceQ < Pieces[Q].Faces.Num(); ++FaceQ)
                {
                    McpCoplanar::FMcpCoplanarMeet Meet;
                    if ((!Pieces[P].bNamed && !Pieces[Q].bNamed) || !McpCoplanar::FacesInOnePlane(Pieces[P].Faces[FaceP], Pieces[Q].Faces[FaceQ], Meet))
                    {
                        continue;
                    }
                    const FString Pair = SearchTestPair(P, FaceP, Q, FaceQ, Meet.Area);
                    if (!bBestOnly)
                    {
                        Out.Add(Pair);
                    }
                    else if (Meet.Area > BestArea)
                    {
                        Best = Pair;
                        BestArea = Meet.Area;
                    }
                }
            }
            if (!Best.IsEmpty())
            {
                Out.Add(Best);
            }
        }
    }
    Out.Sort();
    OutCount = Out.Num();
    return FString::Join(Out, TEXT("\n"));
}

FString SearchTestFound(const TArray<McpCoplanar::FMcpCoplanarPiece>& Pieces, bool bBestOnly)
{
    TArray<FString> Out;
    for (const McpCoplanar::FMcpCoplanarPair& Pair : McpCoplanar::FindPairs(Pieces, bBestOnly))
    {
        Out.Add(SearchTestPair(Pair.Piece, Pair.Face, Pair.Other, Pair.OtherFace, Pair.OverlapArea));
    }
    Out.Sort();
    return FString::Join(Out, TEXT("\n"));
}
} // namespace

// Only faces that reach into a touching piece's box are compared, and that finds what comparing every face with every other
// does: boxes of all sizes on one grid, straight and turned, one of them the ground under the rest, all of them asked about
// or a third. And it gets through a floor of 10,000 balls, each of hundreds of flat faces, of which it reads a few.
bool FMcpCoplanarSearchTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpCoplanar;
    const UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    UStaticMesh* Ball = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
    if (!TestNotNull(TEXT("the engine's cube"), Cube) || !TestNotNull(TEXT("the engine's sphere"), Ball))
    {
        return false;
    }
    FMcpRegionCache Cache;
    FRandomStream Random(7);
    TArray<FMcpCoplanarPiece> Pieces;
    for (int32 Index = 0; Index < SearchTestBoxes; ++Index)
    {
        const double Turns[] = {0.0, 0.0, 30.0, 45.0, 90.0};
        const bool bGround = Index == 0;
        const FVector Size = bGround ? FVector(2000.0, 2000.0, 20.0)
                                     : 10.0 * FVector(Random.RandRange(2, 12), Random.RandRange(2, 12), Random.RandRange(2, 12));
        const FVector Low = 10.0 * FVector(Random.RandRange(0, 40), Random.RandRange(0, 40), Random.RandRange(0, 5));
        const FTransform Transform(FRotator(0.0, bGround ? 0.0 : Turns[Random.RandRange(0, 4)], 0.0),
                                   bGround ? FVector(0.0, 0.0, 10.0) : Low + 0.5 * Size, Size / 100.0);
        FMcpCoplanarPiece& Piece = Pieces.AddDefaulted_GetRef();
        Piece.Bounds = Cube->GetBoundingBox().TransformBy(Transform);
        Piece.Volume = Piece.Bounds.GetVolume();
        AddRegionFaces(MeshRegions(Cube, Cache), Transform, Piece);
    }
    for (const bool bAllNamed : {true, false})
    {
        for (int32 Index = 0; Index < Pieces.Num(); ++Index)
        {
            Pieces[Index].bNamed = bAllNamed || Index % 3 == 0;
        }
        for (const bool bBestOnly : {false, true})
        {
            int32 Count = 0;
            const FString All = SearchTestAll(Pieces, bBestOnly, Count);
            TestTrue(FString::Printf(TEXT("the boxes share planes (%d pairs)"), Count), Count > 100);
            TestEqual(FString::Printf(TEXT("the same pairs as from every face with every other (%s, %s)"), bAllNamed ? TEXT("all named") : TEXT("a third named"),
                                      bBestOnly ? TEXT("the largest of two") : TEXT("all")),
                      SearchTestFound(Pieces, bBestOnly), All);
        }
    }

    UWorld* World = UWorld::CreateWorld(EWorldType::Editor, false, MakeUniqueObjectName(GetTransientPackage(), UWorld::StaticClass(), TEXT("CoplanarSearch")), nullptr, true);
    if (!TestNotNull(TEXT("a world"), World))
    {
        return false;
    }
    World->GetOutermost()->SetFlags(RF_Transient);
    AActor* Floor = World->SpawnActor<AActor>();
    UInstancedStaticMeshComponent* Balls = NewObject<UInstancedStaticMeshComponent>(Floor);
    Balls->SetStaticMesh(Ball);
    Floor->SetRootComponent(Balls);
    Balls->RegisterComponent();
    TArray<FTransform> Places;
    for (int32 Index = 0; Index < SearchTestSide * SearchTestSide; ++Index)
    {
        Places.Add(FTransform(FVector(Index % SearchTestSide * 100.0, Index / SearchTestSide * 100.0, 0.0)));
    }
    Balls->AddInstances(Places, false);
    Balls->UpdateBounds(); // no frame ends here to do it
    const int32 Regions = MeshRegions(Ball, Cache).Num();
    TestTrue(FString::Printf(TEXT("a ball has many flat faces (%d)"), Regions), Regions > 100);
    FMcpCoplanarLimit Limit(20.0);
    FString Note;
    const double Start = FPlatformTime::Seconds();
    const TArray<FMcpCoplanarPiece> Read = CollectPieces(World, FString(), nullptr, &Note, &Limit);
    int32 Kept = 0;
    for (const FMcpCoplanarPiece& Piece : Read)
    {
        Kept += Piece.Faces.Num();
    }
    TestEqual(TEXT("balls side by side share no plane"), FindPairs(Read, true, &Limit).Num(), 0);
    AddInfo(FString::Printf(TEXT("%d balls, %d of %d faces read, %.2f s"), Read.Num(), Kept, Places.Num() * Regions, FPlatformTime::Seconds() - Start));
    TestEqual(TEXT("every ball is looked at"), Read.Num(), Places.Num());
    TestTrue(TEXT("with the faces at its neighbours alone"), Kept < Places.Num() * 20);
    TestTrue(TEXT("and all of it in time"), Note.IsEmpty() && !Limit.bOver);
    World->DestroyWorld(false);
    return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
