// Copyright (c) 2025 EngineWire Contributors

#include "Biome/McpBiome.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpBiomeSolveTest, "EngineWire.PCG.Biome",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
// A 100 x 100 m square (one hectare) sampled every metre; Slope(X) tilts the half past X = 50 m by that many degrees.
McpBiome::FGround BiomeTestGround(double SteepHalfDeg = 0.0)
{
    McpBiome::FGround Ground;
    Ground.Cell = 100.0;
    Ground.Width = Ground.Height = 101;
    const FVector Steep = FVector(-FMath::Sin(FMath::DegreesToRadians(SteepHalfDeg)), 0.0, FMath::Cos(FMath::DegreesToRadians(SteepHalfDeg)));
    for (int32 Y = 0; Y < Ground.Height; ++Y)
    {
        for (int32 X = 0; X < Ground.Width; ++X)
        {
            const bool bSteep = X > 50;
            Ground.Z.Add(bSteep ? (X - 50) * 100.0 * FMath::Tan(FMath::DegreesToRadians(SteepHalfDeg)) : 0.0);
            Ground.Normal.Add(bSteep ? Steep : FVector::UpVector);
            Ground.Valid.Add(1);
        }
    }
    return Ground;
}

McpBiome::FSpecies BiomeTestSpecies(double DensityPerHa, double Spacing, double Radius)
{
    McpBiome::FSpecies Species;
    Species.DensityPerHa = DensityPerHa;
    Species.SpacingCm = Spacing;
    Species.RadiusCm = Radius;
    return Species;
}

double BiomeTestNearest(const McpBiome::FResult& Result, int32 SpeciesA, int32 SpeciesB)
{
    double Nearest = TNumericLimits<double>::Max();
    for (int32 I = 0; I < Result.Instances.Num(); ++I)
    {
        for (int32 J = I + 1; J < Result.Instances.Num(); ++J)
        {
            const McpBiome::FInstance& A = Result.Instances[I];
            const McpBiome::FInstance& B = Result.Instances[J];
            if ((A.Species == SpeciesA && B.Species == SpeciesB) || (A.Species == SpeciesB && B.Species == SpeciesA))
            {
                Nearest = FMath::Min(Nearest, FVector2D::Distance(FVector2D(A.Location), FVector2D(B.Location)));
            }
        }
    }
    return Nearest;
}
} // namespace

// Known answers on analytic ground: the wanted count on one flat hectare, every pair at its spacing or footprints apart,
// nothing on ground steeper than its rule, nothing on a road's verge, tall plants kept out of a sightline while grass
// grows under it, a density no spacing can hold stopped short as no_room, and the same seed the same biome.
bool FMcpBiomeSolveTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpBiome;
    {
        FRequest Request;
        Request.Ground = BiomeTestGround();
        Request.Species.Add(BiomeTestSpecies(100.0, 300.0, 40.0));
        const FResult Result = Solve(Request);
        TestEqual(TEXT("1.02 flat hectares at 100 per ha: 102 wanted, 102 placed"), Result.Species[0].Placed, 102);
        TestEqual(TEXT("its suitable area is the whole hectare"), Result.Species[0].SuitableHa, 1.0201, 0.001);
        TestTrue(TEXT("every pair at least 300 cm apart"), BiomeTestNearest(Result, 0, 0) >= 300.0);
        const FResult Again = Solve(Request);
        bool bSame = Again.Instances.Num() == Result.Instances.Num();
        for (int32 Index = 0; bSame && Index < Result.Instances.Num(); ++Index)
        {
            bSame = Again.Instances[Index].Location.Equals(Result.Instances[Index].Location);
        }
        TestTrue(TEXT("the same seed gives the same biome"), bSame);
        Request.Seed = 1;
        TestFalse(TEXT("another seed another one"), Solve(Request).Instances[0].Location.Equals(Result.Instances[0].Location));
    }
    {
        FRequest Request;
        Request.Ground = BiomeTestGround(40.0);
        FSpecies Flat = BiomeTestSpecies(200.0, 200.0, 30.0);
        Flat.SlopeDeg = FVector2D(0.0, 20.0);
        Request.Species.Add(Flat);
        const FResult Result = Solve(Request);
        bool bAllFlat = Result.Instances.Num() > 0;
        for (const FInstance& Each : Result.Instances)
        {
            bAllFlat &= Each.Location.X <= 5050.0;
        }
        TestTrue(TEXT("a 0-20 degree species grows only on the flat half of a 40 degree hill"), bAllFlat);
        TestEqual(TEXT("its suitable area is the flat half"), Result.Species[0].SuitableHa, 0.5151, 0.001);
    }
    {
        FRequest Request;
        Request.Ground = BiomeTestGround();
        Request.Species.Add(BiomeTestSpecies(300.0, 200.0, 50.0));
        FRoad Road;
        Road.Points = {FVector(0.0, 5000.0, 0.0), FVector(10000.0, 5000.0, 0.0)};
        Road.ClearanceCm = 400.0;
        Request.Roads.Add(Road);
        const FResult Result = Solve(Request);
        bool bOffRoad = Result.Instances.Num() > 0;
        for (const FInstance& Each : Result.Instances)
        {
            bOffRoad &= DistanceToPolyline2D(FVector2D(Each.Location), Road.Points) >= 450.0;
        }
        TestTrue(TEXT("nothing's footprint within 400 cm of the road's centre"), bOffRoad);
    }
    {
        FRequest Request;
        Request.Ground = BiomeTestGround();
        FSpecies Tree = BiomeTestSpecies(150.0, 400.0, 60.0);
        Tree.TopCm = 800.0;
        Tree.SightRadiusCm = 60.0;
        FSpecies Grass = BiomeTestSpecies(2000.0, 120.0, 20.0);
        Grass.TopCm = 30.0;
        Grass.SightRadiusCm = 20.0;
        Request.Species = {Tree, Grass};
        FSightline Line;
        Line.From = FVector(0.0, 5000.0, 160.0);
        Line.To = FVector(10000.0, 5000.0, 160.0);
        Request.Sightlines.Add(Line);
        const FResult Result = Solve(Request);
        int32 TreesInLine = 0, GrassInLine = 0;
        for (const FInstance& Each : Result.Instances)
        {
            const bool bIn = FMath::Abs(Each.Location.Y - 5000.0) < 100.0;
            (Each.Species == 0 ? TreesInLine : GrassInLine) += bIn ? 1 : 0;
        }
        TestEqual(TEXT("no tree stands in the sightline"), TreesInLine, 0);
        TestTrue(TEXT("grass grows under it"), GrassInLine > 0);
        TestTrue(TEXT("tree and grass footprints never overlap (60 + 20 cm)"), BiomeTestNearest(Result, 0, 1) >= 80.0);
    }
    {
        FRequest Request;
        Request.Ground = BiomeTestGround();
        Request.Species.Add(BiomeTestSpecies(1000.0, 1000.0, 50.0));
        const FResult Result = Solve(Request);
        TestEqual(TEXT("1000 per ha at 10 m spacing cannot fit: no_room"), Result.Species[0].Stop, EStop::Room);
        TestEqual(TEXT("and the rule that stopped it is the spacing"), FString(Result.Species[0].StoppedBy()), FString(TEXT("spacing")));
        TestTrue(TEXT("dart throwing still fills most of what fits (about 70 to 120 of 10 m discs)"), Result.Species[0].Placed >= 60 && Result.Species[0].Placed <= 130);
    }
    {
        FSightline Line;
        Line.From = FVector(0.0, 0.0, 100.0);
        Line.To = FVector(1000.0, 0.0, 100.0);
        Line.RadiusCm = 10.0;
        TestTrue(TEXT("a post across the line blocks it"), BlocksSightline(Line, FVector(500.0, 20.0, 0.0), 15.0, 0.0, 200.0));
        TestFalse(TEXT("a post 50 cm aside does not"), BlocksSightline(Line, FVector(500.0, 50.0, 0.0), 15.0, 0.0, 200.0));
        TestFalse(TEXT("grass under it does not"), BlocksSightline(Line, FVector(500.0, 0.0, 0.0), 15.0, 0.0, 50.0));
        TestFalse(TEXT("a post past its end does not"), BlocksSightline(Line, FVector(1100.0, 0.0, 0.0), 15.0, 0.0, 200.0));
        TestEqual(TEXT("distance to an L polyline"), DistanceToPolyline2D(FVector2D(5.0, 5.0), {FVector(0, 0, 0), FVector(10, 0, 0), FVector(10, 10, 0)}), 5.0, 1e-9);
        TestEqual(TEXT("slope of a 45 degree normal"), SlopeDeg(FVector(1, 0, 1)), 45.0, 1e-9);
        // The foot of a lip: three corners flat, the fourth 1 m up across a 1 m cell. Each sample's normal is flat,
        // so a blend says flat. Split from that corner the faces rise 45 degrees; split the other way, one is flat and
        // the one the far corner tops rises 1 m in each of x and y over the cell, atan(sqrt 2) = 54.7 degrees.
        FGround Lip;
        Lip.Cell = 100.0;
        Lip.Width = Lip.Height = 2;
        Lip.Z = {0.0, 0.0, 0.0, 100.0};
        Lip.Normal.Init(FVector::UpVector, 4);
        Lip.Valid.Init(1, 4);
        const FVector2D Range = Lip.SlopeRange(FVector2D(50.0, 50.0));
        TestEqual(TEXT("a lip's flattest face"), Range.X, 0.0, 1e-9);
        TestEqual(TEXT("a lip's steepest face"), Range.Y, FMath::RadiansToDegrees(FMath::Atan(FMath::Sqrt(2.0))), 1e-9);
        double EdgeZ = 0.0;
        FVector EdgeNormal;
        TestFalse(TEXT("a point past the last sample has no ground"), Lip.Sample(FVector2D(150.0, 50.0), EdgeZ, EdgeNormal));
        TestTrue(TEXT("a point on the last sample row has ground"), Lip.Sample(FVector2D(100.0, 100.0), EdgeZ, EdgeNormal));
        TestEqual(TEXT("and it is that sample's height"), EdgeZ, 100.0, 1e-9);
        // A line past a box's corner: 0.3 off the corner diagonally is 0.3 away, though both axes are within 0.3 of it.
        const FBox Unit(FVector(-1.0), FVector(1.0));
        const double Off = 1.0 + 0.3 / FMath::Sqrt(2.0);
        TestEqual(TEXT("a segment past a box's corner"), SegmentToBoxDistance(Unit, FVector(Off - 5.0, Off + 5.0, 0.0), FVector(Off + 5.0, Off - 5.0, 0.0)), 0.3, 1e-6);
        TestEqual(TEXT("a segment through a box"), SegmentToBoxDistance(Unit, FVector(-5.0, 0.0, 0.0), FVector(5.0, 0.0, 0.0)), 0.0, 1e-9);
        TestEqual(TEXT("a segment ending short of a box"), SegmentToBoxDistance(Unit, FVector(-5.0, 0.0, 0.0), FVector(-3.0, 0.0, 0.0)), 2.0, 1e-9);
    }
    return true;
}
#endif

#include "Biome/McpBiomeHandlers.h"
#if WITH_DEV_AUTOMATION_TESTS && MCP_HAS_PCG
#include "Engine/StaticMesh.h"
#include "Testing/McpIsolatedTest.h"
#include "UObject/UObjectGlobals.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpBiomeMeshLifetimeTest, "EngineWire.Preservation.BiomeMeshLifetime",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpBiomeMeshLifetimeTest::RunTest(const FString&)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    McpBiome::FSpec Species, Landmark;
    TWeakObjectPtr<UStaticMesh> Mesh = NewObject<UStaticMesh>(GetTransientPackage(), NAME_None, RF_Transient);
    Species.Meshes.Add(Mesh.Get());
    Landmark.LandmarkMeshes.Add(Mesh.Get());
    auto First = McpBiome::KeepBiomeMeshes(Species);
    auto Second = McpBiome::KeepBiomeMeshes(Landmark);
    First.Reset();
    CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
    TestTrue(TEXT("one completed solve cannot release another job's mesh"), Mesh.IsValid() && Second.Num() == 1 && Second[0].Get() == Mesh.Get());
    Second.Reset();
    CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
    TestFalse(TEXT("the last completed solve releases its mesh"), Mesh.IsValid());
    return true;
}
#endif
