// Copyright (c) 2025 EngineWire Contributors

#include "Domains/ControlActor/Placement/Coplanar/McpCoplanarFaces.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpCoplanarPlanTest, "EngineWire.ControlActor.CoplanarPlan",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
// A unit cube's twelve triangles about the origin, wound as Unreal draws a front face (clockwise seen from outside).
TArray<FVector3f> CoplanarTestCube()
{
    TArray<FVector3f> Out;
    for (int32 Axis = 0; Axis < 3; ++Axis)
    {
        for (int32 Sign = 0; Sign < 2; ++Sign)
        {
            const int32 U = (Axis + 1) % 3, V = (Axis + 2) % 3;
            FVector3f C[4];
            for (int32 K = 0; K < 4; ++K)
            {
                C[K][Axis] = Sign ? 0.5f : -0.5f;
                C[K][U] = (K == 1 || K == 2) ? 0.5f : -0.5f;
                C[K][V] = K >= 2 ? 0.5f : -0.5f;
            }
            Out.Append(Sign ? TArray<FVector3f>{C[0], C[2], C[1], C[0], C[3], C[2]} : TArray<FVector3f>{C[0], C[1], C[2], C[0], C[2], C[3]});
        }
    }
    return Out;
}

// A cube mesh scaled and moved to fill the box Min - Max, read as a level piece is.
McpCoplanar::FMcpCoplanarPiece CoplanarTestBox(int32 Owner, const FVector& Min, const FVector& Max)
{
    McpCoplanar::FMcpCoplanarPiece Piece;
    Piece.Owner = Owner;
    Piece.Bounds = FBox(Min, Max);
    Piece.Volume = Piece.Bounds.GetVolume();
    const FTransform Transform(FQuat::Identity, Piece.Bounds.GetCenter(), Piece.Bounds.GetSize());
    McpCoplanar::AddRegionFaces(McpPlanar::GroupRegions(CoplanarTestCube(), 0.001, 1e-6, 64), Transform, Piece);
    return Piece;
}

// A block of 64 small cubes, 384 flat faces, as rounded and studded meshes have them.
McpCoplanar::FMcpCoplanarPiece CoplanarTestStuds(int32 Owner, const FVector& Min)
{
    const TArray<McpPlanar::FRegion> Cube = McpPlanar::GroupRegions(CoplanarTestCube(), 0.001, 1e-6, 64);
    McpCoplanar::FMcpCoplanarPiece Piece = CoplanarTestBox(Owner, Min, Min + FVector(100.0));
    Piece.Faces.Reset();
    for (int32 At = 0; At < 64; ++At)
    {
        const FVector Middle = Min + 25.0 * FVector(At % 4 + 0.5, At / 4 % 4 + 0.5, At / 16 + 0.5);
        McpCoplanar::AddRegionFaces(Cube, FTransform(FQuat::Identity, Middle, FVector(25.0)), Piece);
    }
    return Piece;
}

// One fix_coplanar pass planned over every pair of Pieces, the pieces moved where it puts them, and the pairs still in
// one plane afterwards.
TArray<McpCoplanar::FMcpCoplanarPair> CoplanarTestPass(TArray<McpCoplanar::FMcpCoplanarPiece>& Pieces,
                                                       McpCoplanar::FMcpCoplanarSettle& OutSettle)
{
    OutSettle = McpCoplanar::SettleCoplanar(Pieces, McpCoplanar::FindPairs(Pieces, false), 1.0);
    for (int32 Index = 0; Index < Pieces.Num(); ++Index)
    {
        Pieces[Index].Bounds = Pieces[Index].Bounds.ShiftBy(OutSettle.Offsets[Index]);
        for (McpCoplanar::FMcpCoplanarFace& Face : Pieces[Index].Faces)
        {
            Face.Center += OutSettle.Offsets[Index];
        }
    }
    return McpCoplanar::FindPairs(Pieces, false);
}

// The faces in one plane among Pieces, every face compared with every other: how many pairs, and their area together.
TPair<int32, double> CoplanarTestEveryPair(const TArray<McpCoplanar::FMcpCoplanarPiece>& Pieces)
{
    TPair<int32, double> Out(0, 0.0);
    for (int32 A = 0; A < Pieces.Num(); ++A)
    {
        for (int32 B = A + 1; B < Pieces.Num(); ++B)
        {
            for (const McpCoplanar::FMcpCoplanarFace& Mine : Pieces[A].Faces)
            {
                for (const McpCoplanar::FMcpCoplanarFace& Theirs : Pieces[B].Faces)
                {
                    McpCoplanar::FMcpCoplanarMeet Meet;
                    if (McpCoplanar::FacesInOnePlane(Mine, Theirs, Meet))
                    {
                        ++Out.Key;
                        Out.Value += Meet.Area;
                    }
                }
            }
        }
    }
    return Out;
}
} // namespace

// Known answers. A|B|C in a row: B's -X end lies partly in A's -X face and its +X end holds C's +X end whole. C comes
// forward first; B going back off A, as the rule prefers, would carry its +X end into C's new plane, so B comes forward
// instead. Four walls of a room overlapping at the corners share sixteen patches (two side planes, the tops and the
// bottoms at each corner); one pass parts them all whichever order the walls come in. A pair of two pinned parts is
// left, with both reasons.
bool FMcpCoplanarPlanTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpCoplanar;
    {
        TArray<FMcpCoplanarPiece> Row = {CoplanarTestBox(0, FVector(0.0, 50.0, 10.0), FVector(100.0, 250.0, 300.0)),
                                         CoplanarTestBox(1, FVector(0.0, 0.0, 0.0), FVector(400.0, 100.0, 100.0)),
                                         CoplanarTestBox(2, FVector(350.0, 10.0, 10.0), FVector(400.0, 90.0, 90.0))};
        TestEqual(TEXT("A|B|C: B in one plane with A, and its other end with C"), FindPairs(Row, false).Num(), 2);
        FMcpCoplanarSettle Settle;
        TestEqual(TEXT("A|B|C: no pair left in one plane"), CoplanarTestPass(Row, Settle).Num(), 0);
        TestEqual(TEXT("A|B|C: no pair handed back"), Settle.Left.Num(), 0);
        TestTrue(TEXT("A|B|C: A stays"), Settle.Offsets[0].IsZero());
        TestTrue(TEXT("A|B|C: B comes forward out of A's face, not into C's plane"), Settle.Offsets[1].Equals(FVector(-1.0, 0.0, 0.0)));
        TestTrue(TEXT("A|B|C: C comes forward out of B's end"), Settle.Offsets[2].Equals(FVector(1.0, 0.0, 0.0)));
    }
    for (const bool bReversed : {false, true})
    {
        // The parts of one Blueprint: north, south, east and west walls 10 thick, each the room's full length.
        TArray<FMcpCoplanarPiece> Room = {CoplanarTestBox(0, FVector(-500.0, 490.0, 0.0), FVector(500.0, 500.0, 300.0)),
                                          CoplanarTestBox(0, FVector(-500.0, -500.0, 0.0), FVector(500.0, -490.0, 300.0)),
                                          CoplanarTestBox(0, FVector(490.0, -500.0, 0.0), FVector(500.0, 500.0, 300.0)),
                                          CoplanarTestBox(0, FVector(-500.0, -500.0, 0.0), FVector(-490.0, 500.0, 300.0))};
        if (bReversed)
        {
            Swap(Room[0], Room[3]);
            Swap(Room[1], Room[2]);
        }
        const TCHAR* Order = bReversed ? TEXT("west first") : TEXT("north first");
        TestEqual(FString::Printf(TEXT("room, %s: four patches at each corner"), Order), FindPairs(Room, false).Num(), 16);
        FMcpCoplanarSettle Settle;
        TestEqual(FString::Printf(TEXT("room, %s: no pair left in one plane"), Order), CoplanarTestPass(Room, Settle).Num(), 0);
        TestEqual(FString::Printf(TEXT("room, %s: no pair handed back"), Order), Settle.Left.Num(), 0);
    }
    {
        TArray<FMcpCoplanarPiece> Parts = {CoplanarTestBox(0, FVector(0.0, 0.0, 0.0), FVector(100.0, 100.0, 100.0)),
                                           CoplanarTestBox(0, FVector(50.0, 10.0, 0.0), FVector(150.0, 90.0, 50.0))};
        Parts[0].PinnedWhy = TEXT("Base is its root");
        Parts[1].PinnedWhy = TEXT("Lid is not a part its Blueprint defines");
        FMcpCoplanarSettle Settle;
        TestEqual(TEXT("pinned: the pair stays"), CoplanarTestPass(Parts, Settle).Num(), 1);
        TestTrue(TEXT("pinned: handed back with both reasons"),
                 Settle.Left.Num() == 1 && Settle.Left[0].Value.Contains(TEXT("root")) &&
                     Settle.Left[0].Value.Contains(TEXT("not a part")));
    }
    {
        // Two actors of eighty studded blocks each, one sunk halfway into the other: every face with every face took minutes.
        TArray<FMcpCoplanarPiece> Walls;
        for (int32 At = 0; At < 160; ++At)
        {
            Walls.Add(CoplanarTestStuds(At % 2, FVector(110.0 * (At / 2), At % 2 * 50.0, 0.0)));
        }
        const TArray<FMcpCoplanarPair> Pairs = FindPairs(Walls, false);
        TestTrue(FString::Printf(TEXT("walls: %d pairs"), Pairs.Num()), Pairs.Num() > 5000);
        const double Began = FPlatformTime::Seconds();
        const FMcpCoplanarSettle Settle = SettleCoplanar(Walls, Pairs, 0.8); // less than the 1 by which two faces must overlap
        TestTrue(FString::Printf(TEXT("walls: planned in %.2f s"), FPlatformTime::Seconds() - Began), FPlatformTime::Seconds() - Began < 3.0);
        TestTrue(TEXT("walls: a move along each axis parts them all"), Settle.Moves.Num() == 3 && Settle.Left.Num() == 0);
        FMcpCoplanarLimit Spent(-1.0);
        const FMcpCoplanarSettle Late = SettleCoplanar(Walls, Pairs, 0.8, &Spent);
        TestTrue(TEXT("walls: past its time it moves nothing and says so"), Late.Moves.Num() == 0 && Late.Left.Num() == Pairs.Num() && Late.Left[0].Value.Contains(TEXT("again")));
    }
    for (const FVector& Where : {FVector::ZeroVector, FVector(40000.0, -30000.0, 500.0)})
    {
        // A heap of boxes on a coarse grid is full of faces in one plane. The search finds each, wherever in the level.
        FRandomStream Random(12);
        const auto Cells = [&Random](int32 From, int32 To) { return 100.0 * Random.RandRange(From, To); };
        TArray<FMcpCoplanarPiece> Heap;
        for (int32 Index = 0; Index < 60; ++Index)
        {
            const FVector Min = Where + FVector(Cells(0, 9), Cells(0, 9), Cells(0, 2));
            Heap.Add(CoplanarTestBox(Index, Min, Min + FVector(Cells(1, 4), Cells(1, 4), Cells(1, 3))));
        }
        const TPair<int32, double> Every = CoplanarTestEveryPair(Heap);
        const TArray<FMcpCoplanarPair> Found = FindPairs(Heap, false);
        double Area = 0.0;
        for (const FMcpCoplanarPair& Pair : Found)
        {
            Area += Pair.OverlapArea;
        }
        TestTrue(FString::Printf(TEXT("heap: %d pairs"), Every.Key), Every.Key > 50);
        TestEqual(TEXT("heap: the search finds as many as comparing every face"), Found.Num(), Every.Key);
        TestEqual(TEXT("heap: and as much of them"), Area, Every.Value, 1.0);
    }
    return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
