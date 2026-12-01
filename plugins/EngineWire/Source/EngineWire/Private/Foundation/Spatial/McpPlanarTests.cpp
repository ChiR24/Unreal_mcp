// Copyright (c) 2025 EngineWire Contributors

#include "Foundation/Spatial/McpPlanarRegions.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPlanarTest, "EngineWire.Foundation.Spatial.Planar",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
// An axis-aligned box's twelve triangles, wound clockwise seen from outside as Unreal draws a front face.
TArray<FVector3f> BoxTriangles(const FVector3f& Min, const FVector3f& Max)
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
                C[K][Axis] = Sign ? Max[Axis] : Min[Axis];
                C[K][U] = (K == 1 || K == 2) ? Max[U] : Min[U];
                C[K][V] = (K >= 2) ? Max[V] : Min[V];
            }
            // Counter-clockwise about +Axis is C0 C1 C2; clockwise seen from outside the + side reverses it.
            if (Sign)
            {
                Out.Append({C[0], C[2], C[1], C[0], C[3], C[2]});
            }
            else
            {
                Out.Append({C[0], C[1], C[2], C[0], C[2], C[3]});
            }
        }
    }
    return Out;
}

// A square of side Size from Origin, cut into Cuts x Cuts cells of two triangles each, as 2D corners.
TArray<FVector2D> Tiles(const FVector2D& Origin, double Size, int32 Cuts)
{
    TArray<FVector2D> Out;
    const double Step = Size / Cuts;
    for (int32 X = 0; X < Cuts; ++X)
    {
        for (int32 Y = 0; Y < Cuts; ++Y)
        {
            const FVector2D P = Origin + FVector2D(X * Step, Y * Step);
            Out.Append({P, P + FVector2D(Step, 0), P + FVector2D(Step, Step), P, P + FVector2D(Step, Step), P + FVector2D(0, Step)});
        }
    }
    return Out;
}
} // namespace

// Known answers: a cube is six regions of 10000 cm2 each, each facing out; a box and a step on top of it in one mesh
// share the top plane only where their tops are level. Two unit squares a half apart overlap by a half; squares cut
// into 400 and 2500 triangles take the grid path and give the same exact area as two triangles each do; squares that
// only touch along an edge cover nothing; either winding gives the same answer.
bool FMcpPlanarTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    const TArray<McpPlanar::FRegion> Cube = McpPlanar::GroupRegions(BoxTriangles(FVector3f(-50), FVector3f(50)), 0.01, 1.0, 64);
    TestEqual(TEXT("a cube is six flat regions"), Cube.Num(), 6);
    bool bOut = true;
    for (const McpPlanar::FRegion& Region : Cube)
    {
        bOut &= FMath::IsNearlyEqual(Region.Area, 10000.0, 1e-3) && FMath::IsNearlyEqual(Region.Offset, 50.f, 1e-3f);
    }
    TestTrue(TEXT("each of 100 x 100 cm, facing out (offset +50 along its own normal)"), bOut);

    TArray<FVector3f> Step = BoxTriangles(FVector3f(0, 0, 0), FVector3f(200, 100, 100));
    Step.Append(BoxTriangles(FVector3f(0, 0, 100), FVector3f(100, 100, 150)));
    const TArray<McpPlanar::FRegion> Stepped = McpPlanar::GroupRegions(Step, 0.01, 1.0, 64);
    const int32 Tops = Stepped.FilterByPredicate([](const McpPlanar::FRegion& R) { return R.Normal.Z > 0.99f; }).Num();
    TestEqual(TEXT("a box with a step on top faces up in two planes"), Tops, 2);
    TestEqual(TEXT("a region under MinArea is left out"), McpPlanar::GroupRegions(BoxTriangles(FVector3f(0), FVector3f(1)), 0.01, 2.0, 64).Num(), 0);

    const McpPlanar::FOverlap Half = McpPlanar::Overlap(Tiles(FVector2D(0, 0), 1.0, 1), Tiles(FVector2D(0.5, 0), 1.0, 1));
    TestEqual(TEXT("two unit squares half a side apart overlap by a half"), Half.Area, 0.5, 1e-9);
    TestEqual(TEXT("over a box half a unit wide"), Half.Box.GetSize().X, 0.5, 1e-9);

    const McpPlanar::FOverlap Fine = McpPlanar::Overlap(Tiles(FVector2D(0, 0), 100.0, 20), Tiles(FVector2D(30, 40), 100.0, 50));
    TestEqual(TEXT("400 against 5000 triangles: the grid gives the exact 70 x 60"), Fine.Area, 4200.0, 1e-6);

    TestEqual(TEXT("squares that only touch at an edge cover nothing"),
              McpPlanar::Overlap(Tiles(FVector2D(0, 0), 1.0, 1), Tiles(FVector2D(1, 0), 1.0, 1)).Area, 0.0, 1e-12);

    TArray<FVector2D> Reversed = Tiles(FVector2D(0.5, 0), 1.0, 1);
    Swap(Reversed[1], Reversed[2]);
    Swap(Reversed[4], Reversed[5]);
    TestEqual(TEXT("either winding gives the same area"),
              McpPlanar::Overlap(Tiles(FVector2D(0, 0), 1.0, 1), Reversed).Area, 0.5, 1e-9);
    return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
