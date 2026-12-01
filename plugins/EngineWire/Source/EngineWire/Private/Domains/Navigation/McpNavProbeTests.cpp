// Copyright (c) 2025 EngineWire Contributors
// The probe world against Recast itself: a wall across a floor with one gap in it, walked through or not, for the
// level's agent and for a finer one. PassableGap must be wide enough wherever the gap falls on the nav mesh's cells.
// Ground given as triangles, with the agent's steepest slope.
#include "Domains/Navigation/McpNavProbe.h"

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpNavProbeGapTest, "EngineWire.Navigation.Probe.Gap", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
// Whether a person walks from one side of a wall at x = 0 to the other through a gap Gap wide starting at y = From.
bool Walks(McpNavProbe::FProbe& Probe, const TArray<int32>& Wall, double From, double Gap, FString& Why)
{
    Probe.Move(Wall[0], FTransform(FVector(0.0, From - 300.0, 100.0)));
    Probe.Move(Wall[1], FTransform(FVector(0.0, From + Gap + 300.0, 100.0)));
    if (!Probe.Build(Why)) return false;
    return Probe.Path(FVector(-200.0, 0.0, 40.0), FVector(200.0, 0.0, 40.0), FVector(50.0, 50.0, 200.0)).bReached;
}
} // namespace

bool FMcpNavProbeGapTest::RunTest(const FString& Parameters)
{
    McpNavProbe::FAgent Level = McpNavProbe::LevelAgent(nullptr);
    McpNavProbe::FAgent Fine = Level;
    Fine.CellSize = 5.0;
    Fine.CellHeight = 5.0;
    for (const McpNavProbe::FAgent& Agent : {Level, Fine})
    {
        McpNavProbe::FProbe Probe;
        FString Why;
        if (!TestTrue(TEXT("the probe world begins"), Probe.Begin(FBox(FVector(-300.0, -300.0, 0.0), FVector(300.0, 300.0, 250.0)), Agent, Why)))
        {
            AddError(Why);
            return false;
        }
        const TArray<int32> Wall{Probe.AddBox(FVector::ZeroVector, FVector(10.0, 300.0, 100.0), 0.0), Probe.AddBox(FVector::ZeroVector, FVector(10.0, 300.0, 100.0), 0.0)};
        const double Need = McpNavProbe::PassableGap(Agent);
        double Widest = 0.0; // the widest gap no path went through, over where it fell on the cells
        for (int32 Shift = 0; Shift < 4; ++Shift)
        {
            const double From = -60.0 + Shift * 0.27 * Agent.CellSize;
            TestTrue(FString::Printf(TEXT("radius %.0f on %.0f cm cells walks a %.0f cm gap at %.1f"), Agent.Radius, Agent.CellSize, Need, From),
                     Walks(Probe, Wall, From, Need, Why));
            double Lo = 0.0, Hi = Need; // Lo is not walked through, Hi is
            while (Hi - Lo > 1.0)
            {
                const double Mid = 0.5 * (Lo + Hi);
                (Walks(Probe, Wall, From, Mid, Why) ? Hi : Lo) = Mid;
            }
            Widest = FMath::Max(Widest, Lo);
        }
        AddInfo(FString::Printf(TEXT("radius %.0f on %.0f cm cells: no path through %.0f cm, PassableGap %.0f cm"), Agent.Radius, Agent.CellSize, Widest, Need));
        TestTrue(TEXT("PassableGap is within a cell of the widest gap no path goes through"), Widest >= Need - Agent.CellSize);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpNavProbeSurfaceTest, "EngineWire.Navigation.Probe.Surface", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Ground given as triangles: two terraces joined by a ramp, walked up when the ramp is under the agent's steepest slope
// and not when it is over it; and nothing is walked where no surface was given.
bool FMcpNavProbeSurfaceTest::RunTest(const FString& Parameters)
{
    McpNavProbe::FAgent Agent = McpNavProbe::LevelAgent(nullptr);
    Agent.MaxSlopeDeg = 30.0;
    for (const double Ramp : {20.0, 40.0})
    {
        const double Rise = 400.0 * FMath::Tan(FMath::DegreesToRadians(Ramp));
        TArray<FVector> Vertices;
        for (const double X : {-600.0, -200.0, 200.0, 600.0})
        {
            for (const double Y : {-300.0, 300.0})
            {
                Vertices.Add(FVector(X, Y, X <= -200.0 ? 0.0 : Rise));
            }
        }
        TArray<int32> Triangles;
        for (int32 Strip = 0; Strip < 3; ++Strip)
        {
            const int32 A = 2 * Strip, B = A + 2, C = A + 3, D = A + 1; // counter-clockwise seen from above
            Triangles.Append({A, B, C, A, C, D});
        }
        McpNavProbe::FProbe Probe;
        FString Why;
        if (!TestTrue(TEXT("the probe world begins"), Probe.Begin(FBox(FVector(-700.0, -400.0, -1000.0), FVector(700.0, 400.0, Rise + 300.0)), Agent, Why)) ||
            !TestTrue(TEXT("the ground is a surface"), Probe.AddSurface(Vertices, Triangles) != INDEX_NONE) || !TestTrue(TEXT("it builds"), Probe.Build(Why)))
        {
            AddError(Why);
            return false;
        }
        const FVector Extent(50.0, 50.0, 150.0);
        TestTrue(FString::Printf(TEXT("the lower terrace is walkable (%.0f deg ramp)"), Ramp), Probe.OnMesh(FVector(-400.0, 0.0, 40.0), Extent));
        TestTrue(FString::Printf(TEXT("the upper terrace is walkable (%.0f deg ramp)"), Ramp), Probe.OnMesh(FVector(400.0, 0.0, Rise + 40.0), Extent));
        const McpNavProbe::FReach Up = Probe.Path(FVector(-400.0, 0.0, 40.0), FVector(400.0, 0.0, Rise + 40.0), Extent);
        TestEqual(FString::Printf(TEXT("a %.0f deg ramp under a 30 deg agent (%s)"), Ramp, *Up.Reason), Up.bReached, Ramp < 30.0);
        TestFalse(TEXT("no nav mesh off the surface"), Probe.OnMesh(FVector(0.0, 380.0, Rise + 40.0), FVector(10.0, 10.0, 50.0)));
    }
    return true;
}

#endif
