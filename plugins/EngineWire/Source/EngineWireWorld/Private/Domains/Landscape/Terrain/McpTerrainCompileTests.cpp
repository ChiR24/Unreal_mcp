// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Landscape/Terrain/McpTerrainCompile.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpTerrainCompileTest, "EngineWire.Landscape.TerrainCompile",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
McpTerrainCompile::FSpec TerrainTestSpec()
{
    McpTerrainCompile::FSpec Spec;
    Spec.Width = Spec.Height = 128;
    Spec.CellCm = 100.0;
    return Spec;
}

double TerrainTestAt(const McpTerrainCompile::FSurface& Surface, int32 X, int32 Y)
{
    return Surface.Grid.Heights[Y * Surface.Grid.Width + X];
}
} // namespace

// Known answers: nothing asked leaves the base; a peak rises to near its summit and falls off; a pad is flat at its floor
// after noise and erosion; a path between a valley floor and a high pad keeps its grade; the grade profile of a cliff.
bool FMcpTerrainCompileTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpTerrainCompile;
    {
        FSpec Spec = TerrainTestSpec();
        Spec.BaseCm = 250.0;
        const FSurface Flat = Shape(Spec);
        TestEqual(TEXT("no landform, no noise: the base everywhere"), TerrainTestAt(Flat, 64, 64), 250.0, 0.5);
    }
    {
        FSpec Spec = TerrainTestSpec();
        Spec.Peaks.Add({{64.0, 64.0}, 3000.0, 30.0});
        const FSurface Peak = Shape(Spec);
        TestTrue(TEXT("a 30 m peak reaches most of its height"), TerrainTestAt(Peak, 64, 64) > 2000.0 && TerrainTestAt(Peak, 64, 64) <= 3000.0);
        TestTrue(TEXT("and falls off away from it"), TerrainTestAt(Peak, 64, 84) < TerrainTestAt(Peak, 64, 70) && TerrainTestAt(Peak, 2, 2) < 300.0);
    }
    {
        FSpec Spec = TerrainTestSpec();
        Spec.Peaks.Add({{30.0, 30.0}, 4000.0, 25.0});
        Spec.Pads.Add({{90.0, 90.0}, 1500.0, 8.0});
        FLine Valley;
        Valley.Points = {{10.0, 120.0}, {120.0, 120.0}};
        Valley.HeightCm = -500.0;
        Valley.WidthCells = 10.0;
        Spec.Valleys.Add(Valley);
        FLine Path;
        Path.Points = {{90.0, 90.0}, {60.0, 118.0}};
        Path.WidthCells = 3.0;
        Path.MaxGrade = 0.2;
        Spec.Paths.Add(Path);
        Spec.RoughnessCm = 300.0;
        Spec.FeatureCells = 30.0;
        FSurface Surface = Shape(Spec);
        McpTerrainErosion::Fill(Surface.Grid);
        McpTerrainErosion::Thermal(Surface.Grid, 40.0, 4);
        Restore(Surface, Spec.BlendCells);
        double PadError = 0.0;
        for (int32 Y = 84; Y <= 96; ++Y)
        {
            for (int32 X = 84; X <= 96; ++X)
            {
                PadError = FVector2D::Distance(FVector2D(X, Y), FVector2D(90, 90)) <= 8.0 ? FMath::Max(PadError, FMath::Abs(TerrainTestAt(Surface, X, Y) - 1500.0)) : PadError;
            }
        }
        TestEqual(TEXT("the pad is flat at 15 m after noise and erosion"), PadError, 0.0, 1e-6);
        double Steepest = 0.0;
        for (int32 Step = 9; Step < 36; ++Step)
        {
            const FVector2D A = FMath::Lerp(FVector2D(90, 90), FVector2D(60, 118), (Step - 1) / 41.0), B = FMath::Lerp(FVector2D(90, 90), FVector2D(60, 118), Step / 41.0);
            const double Rise = FMath::Abs(TerrainTestAt(Surface, FMath::RoundToInt(B.X), FMath::RoundToInt(B.Y)) - TerrainTestAt(Surface, FMath::RoundToInt(A.X), FMath::RoundToInt(A.Y)));
            const double Run = FVector2D::Distance(FVector2D(FMath::RoundToInt(A.X), FMath::RoundToInt(A.Y)), FVector2D(FMath::RoundToInt(B.X), FMath::RoundToInt(B.Y))) * 100.0;
            Steepest = Run > 0.0 ? FMath::Max(Steepest, Rise / Run) : Steepest;
        }
        TestTrue(FString::Printf(TEXT("the path down from the pad keeps under 20%% (steepest %.3f)"), Steepest), Steepest <= 0.2 + 1e-6);
    }
    {
        const TArray<double> Cliff = GradeProfile({0.0, 0.0, 1000.0, 1000.0}, 100.0, 0.5);
        TestTrue(TEXT("a 10 m cliff over 1 m steps at 50% becomes a ramp"), FMath::Abs(Cliff[2] - Cliff[1]) <= 50.0 + 1e-9 && FMath::Abs(Cliff[1] - Cliff[0]) <= 50.0 + 1e-9);
        TestTrue(TEXT("noise stays in [-1, 1]"), FMath::Abs(Noise(12.3, 45.6, 30.0, 7)) <= 1.0);
    }
    {
        // A flat 40 x 40 grid with a 5 m wall across x = 20 for y < 30: the audit's known answers.
        McpTerrainErosion::FGrid Grid;
        Grid.Width = Grid.Height = 40;
        Grid.Heights.Init(0.0, 1600);
        for (int32 Y = 0; Y < 30; ++Y)
        {
            Grid.Heights[Y * 40 + 20] = 500.0;
        }
        FAuditSpec Rules;
        Rules.Pads.Add({{8.0, 8.0}, 0.0, 4.0});
        Rules.PadHeightGiven.Add(true);
        FLine Across;
        Across.Points = {{10.0, 10.0}, {30.0, 10.0}};
        Across.MaxGrade = 0.2;
        Rules.Paths.Add(Across);
        Rules.Reach.Add({{10.0, 10.0}, {30.0, 10.0}, 0.2});
        Rules.Reach.Add({{10.0, 10.0}, {90.0, 10.0}, 0.2});
        const FAudit Audit = McpTerrainCompile::Audit(Grid, Rules);
        TestTrue(TEXT("a pad on flat ground passes"), Audit.Pads[0].bPass && Audit.Pads[0].Measured == 0.0);
        TestTrue(TEXT("a path over the wall fails at it"), !Audit.Paths[0].bPass && FMath::IsNearlyEqual(Audit.Paths[0].Measured, 5.0) && FMath::RoundToInt(Audit.Paths[0].Worst.X) >= 20);
        // Round the wall's end at y 30: about 48 cells against the straight 20.
        TestTrue(TEXT("the walk goes round the wall"), Audit.Reach[0].bPass && Audit.Reach[0].Measured > 40.0);
        TestTrue(TEXT("a place off the grid is inconclusive"), !Audit.Reach[1].bInside && Audit.Inconclusive == 1 && Audit.Failed == 1);
        TestTrue(TEXT("most of the grid is walkable"), Audit.WalkableShare > 0.9 && Audit.WalkableShare < 1.0 && Audit.MaxSlopeDeg > 60.0);
    }
    return true;
}
#endif
