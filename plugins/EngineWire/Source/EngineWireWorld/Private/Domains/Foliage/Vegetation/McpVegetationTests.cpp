// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Foliage/Vegetation/McpVegetation.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpVegetationTest, "EngineWire.Foliage.Vegetation",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpVegetationEdgeTest, "EngineWire.Foliage.GroundEdge",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// An area of two and a half cells a side on a floor that ends just short of it: the last column and row are read on the part of
// them inside the area, which stands on the floor, not at the middle of the whole cell, which does not.
bool FMcpVegetationEdgeTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    UWorld* World = GEditor->GetEditorWorldContext().World();
    AStaticMeshActor* Floor = World->SpawnActor<AStaticMeshActor>(FVector(880120.0, 880120.0, 1000.0), FRotator::ZeroRotator);
    if (!TestNotNull(TEXT("a floor"), Floor))
    {
        return false;
    }
    Floor->GetStaticMeshComponent()->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
    Floor->SetActorScale3D(FVector(2.4, 2.4, 1.0));
    McpVegetation::FGround Ground;
    FString Why;
    const TSet<const AActor*> Named = {Floor};
    const bool bRead = McpVegetation::ReadGround(World, FBox2D(FVector2D(880000.0), FVector2D(880250.0)), 100.0, Named, FPlatformTime::Seconds() + 30.0, Ground, Why);
    int32 Off = 0;
    for (const auto Kind : Ground.Kind)
    {
        Off += Kind == 1 ? 0 : 1;
    }
    TestTrue(FString::Printf(TEXT("nine cells, all on the floor (%d, %d off it) %s"), Ground.Kind.Num(), Off, *Why), bRead && Ground.Kind.Num() == 9 && Off == 0);
    World->EditorDestroyActor(Floor, false);
    return true;
}

namespace
{
// A flat ground of Side x Side cells of 50 cm from the origin, all ground unless Blocked marks a cell.
McpVegetation::FGround VegetationTestGround(int32 Side, TFunctionRef<bool(int32, int32)> Blocked, float NormalZ = 1.0f)
{
    McpVegetation::FGround Ground;
    Ground.Cell = 50.0;
    Ground.Width = Ground.Height = Side;
    Ground.Origin = FVector2D(25.0);
    Ground.Z.Init(0.0f, Side * Side);
    Ground.Normal.Init(FVector3f(FMath::Sqrt(1.0f - NormalZ * NormalZ), 0.0f, NormalZ), Side * Side);
    Ground.Kind.Init(1, Side * Side);
    for (int32 Y = 0; Y < Side; ++Y)
    {
        for (int32 X = 0; X < Side; ++X)
        {
            Ground.Kind[Y * Side + X] = Blocked(X, Y) ? 2 : 1;
        }
    }
    Ground.ComputeClearance();
    return Ground;
}

McpVegetation::FSpecies VegetationTestShrub()
{
    McpVegetation::FSpecies Shrub;
    Shrub.CollisionRadiusCm = 60.0;
    Shrub.ShadeRadiusCm = 0.0;
    Shrub.MinScale = 0.5;
    Shrub.MaxScale = 1.0;
    Shrub.MaxAge = 4.0;
    Shrub.SeedsPerYear = 3;
    Shrub.SpreadCm = 150.0;
    Shrub.SpreadVarianceCm = 50.0;
    Shrub.InitialPerHectare = 400.0;
    return Shrub;
}
} // namespace

// Known answers: the collision and shade rules on pairs; density against its limits; a growth on flat ground leaves no
// two shrubs colliding, keeps clear of an obstacle, keeps what stood, repeats from its seed, and takes no steep ground.
bool FMcpVegetationTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpVegetation;
    {
        FSpecies Tree;
        Tree.Layer = 1;
        Tree.ShadeRadiusCm = 300.0;
        Tree.MinScale = 1.0;
        Tree.MaxScale = 2.0;
        Tree.MaxAge = 10.0;
        FSpecies Grass;
        Grass.ShadeRadiusCm = 10.0;
        const TArray<FSpecies> Kinds = {Grass, Tree, Grass};
        TestEqual(TEXT("half way to its age, half way to its size"), ScaleForAge(Tree, 5.0), 1.5, 1e-9);
        const FPlant A{{0.0, 0.0}, 0, 0.0, 1.0, false}, B{{150.0, 0.0}, 0, 0.0, 1.0, false};
        TestTrue(TEXT("two 1 m plants 1.5 m apart collide"), Collide(A, B, Kinds, 0.0));
        TestFalse(TEXT("not when half their reach may overlap"), Collide(A, B, Kinds, 0.5));
        const FPlant Oak{{100.0, 0.0}, 1, 0.0, 1.0, false};
        TestFalse(TEXT("a tree and grass are on different layers: no collision"), Collide(A, Oak, Kinds, 0.0));
        TestTrue(TEXT("grass a metre from a tree is in its 3 m shade"), ShadedBy(A, Oak, Kinds));
        TArray<FSpecies> Tolerant = Kinds;
        Tolerant[0].bGrowsInShade = true;
        TestFalse(TEXT("grass that grows in shade is not shaded"), ShadedBy(A, Oak, Tolerant));
        FJudgeRules Rules;
        Rules.Area = FBox2D(FVector2D(0.0), FVector2D(10000.0));
        Rules.MinPerHectare = {20.0, -1.0, -1.0};
        Rules.MaxPerHectare = {-1.0, -1.0, 1.0};
        TArray<FPlant> Ten;
        for (int32 Index = 0; Index < 10; ++Index)
        {
            Ten.Add({{500.0 + Index * 900.0, 500.0}, Index < 8 ? 0 : 2, 0.0, 1.0, false});
        }
        const FJudged Judged = Judge(Ten, Kinds, Rules);
        TestTrue(TEXT("eight a hectare against a floor of 20 is under; two against a ceiling of 1 is over"),
                 Judged.Density[0] == -1 && Judged.Density[1] == 0 && Judged.Density[2] == -2 && FMath::IsNearlyEqual(Judged.PerHectare[0], 8.0));
        TestEqual(TEXT("and none of the ten collide"), Judged.Collisions.Num(), 0);
    }
    {
        // 25 m x 25 m of flat ground with a 3 m square obstacle in its middle.
        const FGround Ground = VegetationTestGround(50, [](int32 X, int32 Y) { return X >= 22 && X < 28 && Y >= 22 && Y < 28; });
        FGrowSpec Spec;
        Spec.Species = {VegetationTestShrub()};
        Spec.Area = FBox2D(FVector2D(0.0), FVector2D(2500.0));
        Spec.Years = 12;
        Spec.Seed = 7;
        const TArray<FPlant> Standing = {{{300.0, 300.0}, 0, 0.0, 1.0, true}, {{340.0, 300.0}, 0, 0.0, 1.0, true}};
        const FGrowth Growth = Grow(Spec, Ground, Standing);
        const FJudged Judged = Judge(Growth.Plants, Spec.Species, FJudgeRules());
        TestTrue(FString::Printf(TEXT("shrubs grew (%d) and some were crowded out (%d)"), Growth.Plants.Num(), Growth.Crowded), Growth.Plants.Num() > 20 && Growth.Crowded > 0);
        // The only collision left is the two that stood touching before.
        TestTrue(TEXT("no grown shrub collides"), Judged.Collisions.Num() == 1 && Judged.Collisions[0] == FIntPoint(0, 1));
        TestTrue(TEXT("both that stood are kept"), Growth.Plants.Num() >= 2 && Growth.Plants[0].bStanding && Growth.Plants[1].bStanding);
        double Nearest = 1e9;
        for (const FPlant& Plant : Growth.Plants)
        {
            const FVector2D Off(FMath::Max(0.0, FMath::Abs(Plant.At.X - 1250.0) - 150.0), FMath::Max(0.0, FMath::Abs(Plant.At.Y - 1250.0) - 150.0));
            Nearest = FMath::Min(Nearest, Off.Size());
        }
        TestTrue(FString::Printf(TEXT("every shrub keeps its full-grown 60 cm clear of the obstacle (nearest %.0f cm)"), Nearest), Nearest >= 60.0 - 25.0);
        const FGrowth Again = Grow(Spec, Ground, Standing);
        TestTrue(TEXT("the same seed grows the same"), Again.Plants.Num() == Growth.Plants.Num() && Again.Plants.Last().At == Growth.Plants.Last().At);
    }
    {
        const FGround Steep = VegetationTestGround(20, [](int32, int32) { return false; }, FMath::Cos(FMath::DegreesToRadians(45.0f)));
        FGrowSpec Spec;
        Spec.Species = {VegetationTestShrub()};
        Spec.Species[0].MaxSlopeDeg = 30.0;
        Spec.Area = FBox2D(FVector2D(0.0), FVector2D(1000.0));
        const FGrowth Growth = Grow(Spec, Steep, {});
        TestTrue(TEXT("nothing takes root on 45 degree ground when 30 is the most"), Growth.Plants.Num() == 0 && Growth.Unfit > 0);
    }
    return true;
}
#endif
