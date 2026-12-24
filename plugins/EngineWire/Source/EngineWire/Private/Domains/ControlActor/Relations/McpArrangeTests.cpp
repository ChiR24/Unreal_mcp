// Copyright (c) 2025 EngineWire Contributors

#include "Domains/ControlActor/Relations/McpArrange.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpArrangeTest, "EngineWire.ControlActor.Arrange", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Known answers: a box alone in the open, asked to stand near, next to or against another from 3 m, 12 m and 40 m away,
// does. What wandering costs held it short by a fiftieth of its way, so "near within 60" ended at 66 cm and was answered
// as failed. Bounds are measured as the reply judges near: the straight way between them.
bool FMcpArrangeTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpArrange;
    const auto Box = [](const FVector& At, double Yaw, bool bMover)
    {
        FBody Out;
        Out.Location = Out.Seed = At;
        Out.Yaw = Out.SeedYaw = Yaw;
        Out.Half = FVector(50.0, 40.0, 50.0);
        Out.bMover = bMover;
        return Out;
    };
    const auto BoundsOf = [](const FBody& Body)
    {
        const McpBoxSat::FFootprint Foot = Footprint(Body);
        const FVector2D Reach(McpBoxSat::Reach(Foot, FVector2D(1.0, 0.0)), McpBoxSat::Reach(Foot, FVector2D(0.0, 1.0)));
        const FVector2D Tall = Heights(Body);
        return FBox(FVector(Foot.Center - Reach, Tall.X), FVector(Foot.Center + Reach, Tall.Y));
    };
    for (const double Away : {300.0, 1200.0, 4000.0})
    {
        for (const TCHAR* Kind : {TEXT("near"), TEXT("nextTo"), TEXT("against")})
        {
            for (const double Turned : {0.0, 0.5})
            {
                TArray<FBody> Bodies = {Box(FVector(-Away, 0.4 * Away, 50.0), 0.0, true), Box(FVector(0.0, 0.0, 50.0), Turned, false)};
                Solve(Bodies, {{0, 1, Kind, 60.0}}, 1, 4000, 5.0);
                const double Gap = FMath::Sqrt(BoundsOf(Bodies[0]).ComputeSquaredDistanceToBox(BoundsOf(Bodies[1])));
                const double Between = McpBoxSat::Separation(Footprint(Bodies[0]), Footprint(Bodies[1]));
                const bool bNear = FCString::Strcmp(Kind, TEXT("near")) == 0;
                TestTrue(FString::Printf(TEXT("%s from %.0f cm, the other turned %.1f: %.1f cm between bounds, %.1f between sides"), Kind, Away, Turned, Gap, Between),
                         bNear ? Gap <= 60.0 && Between >= 0.0 : Between >= 0.0 && Between <= 1.0);
            }
        }
    }
    return true;
}
#endif
