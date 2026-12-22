// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Sequence/CameraPath/McpCameraPath.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpCameraPathTest, "EngineWire.Sequence.CameraPath",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Toric space round trips exactly; the route keeps to the safe cells and the turn limit; the model check finds the
// shortest play into an unsafe state, and none when the drift cannot reach it.
bool FMcpCameraPathTest::RunTest(const FString&)
{
    using namespace McpCameraPath;
    McpFrameShot::FLens Lens;
    Lens.TanHalfH = 0.5;
    Lens.TanHalfV = 0.28;
    {
        FRandomStream Random(7);
        double Worst = 0.0, WorstCoords = 0.0;
        for (int32 Trial = 0; Trial < 200; ++Trial)
        {
            const FVector A = Random.GetUnitVector() * 500.0, B = A + Random.GetUnitVector() * Random.FRandRange(50.0, 800.0);
            const FVector2D SA(Random.FRandRange(-0.8, -0.1), Random.FRandRange(-0.6, 0.6)), SB(Random.FRandRange(0.1, 0.8), Random.FRandRange(-0.6, 0.6));
            const double Alpha = McpToric::Alpha(SA, SB, Lens);
            McpToric::FCoords C;
            C.Beta = Random.FRandRange(0.1, 0.9) * (PI - Alpha);
            C.Phi = Random.FRandRange(-PI, PI);
            const FVector Camera = McpToric::Position(A, B, Alpha, C);
            const FRotator Rotation = McpToric::Orientation(Camera, A, B, SA, SB, Lens).Rotator();
            FVector2D PA, PB;
            const bool bSeen = McpFrameShot::Project(A, Camera, Rotation, Lens, PA) && McpFrameShot::Project(B, Camera, Rotation, Lens, PB);
            Worst = FMath::Max(Worst, bSeen ? FMath::Max(FVector2D::Distance(PA, SA), FVector2D::Distance(PB, SB)) : 1.0);
            const McpToric::FCoords Back = McpToric::CoordsOf(Camera, A, B);
            WorstCoords = FMath::Max(WorstCoords, FMath::Abs(Back.Beta - C.Beta) + FMath::Abs(FMath::UnwindRadians(Back.Phi - C.Phi)));
        }
        TestTrue(FString::Printf(TEXT("both subjects land on their screen points from anywhere on the torus (worst %.2e)"), Worst), Worst < 1e-4);
        TestTrue(FString::Printf(TEXT("toric coordinates round trip (worst %.2e)"), WorstCoords), WorstCoords < 1e-6);
    }
    const FVector A(0.0, 0.0, 100.0), B(300.0, 0.0, 100.0);
    FWorld Open;
    Open.Subjects = [&](double, FVector& OutA, FVector& OutB) { OutA = A; OutB = B; };
    Open.Judge = [](const FVector&, const FQuat&, double) { FVerdict V; V.Clearance = 500.0; return V; };
    FProblem Problem;
    Problem.Lens = Lens;
    Problem.Seconds = 3.0;
    Problem.Step = 0.25;
    Problem.Side = 1;
    {
        const FPath Path = Plan(Open, Problem);
        // The samples are read only once there is a route of them: a failed plan has none to index.
        if (TestTrue(TEXT("an open level has a route"), Path.Error.IsEmpty() && Path.Samples.Num() == 13))
        {
            bool bStill = true;
            for (const FPathSample& S : Path.Samples)
            {
                bStill &= FMath::IsNearlyEqual(S.Coords.Beta, Path.Samples[0].Coords.Beta) && FMath::IsNearlyEqual(S.Coords.Phi, Path.Samples[0].Coords.Phi);
            }
            TestTrue(TEXT("with nothing in the way the camera holds still"), bStill);
            TestTrue(TEXT("on the side asked"), Path.Side == 1 && FMath::Cos(Path.Samples[0].Coords.Phi) > 0.0);
        }
    }
    {
        // High cameras are blocked until 0.5 s and low ones from 1 s to 2 s: the route must rise through 40 degrees in
        // half a second, and keep to the turn limit doing it.
        FWorld Wall = Open;
        Wall.Judge = [&](const FVector& Location, const FQuat&, double Seconds) {
            FVerdict V;
            V.Clearance = 500.0;
            const FVector Mid = (A + B) * 0.5;
            const double Elevation = FMath::Atan2(Location.Z - Mid.Z, FVector::Dist2D(Location, Mid));
            const bool bLow = Elevation < FMath::DegreesToRadians(40.0);
            if ((Seconds >= 1.0 && Seconds <= 2.0 && bLow) || (Seconds <= 0.5 && !bLow))
            {
                V.bSafe = false;
                V.Kind = TEXT("clip");
            }
            return V;
        };
        const FPath Path = Plan(Wall, Problem);
        bool bSafe = Path.Error.IsEmpty(), bWithinTurn = true;
        for (int32 I = 0; I < Path.Samples.Num(); ++I)
        {
            bSafe &= Path.Samples[I].Verdict.bSafe;
            if (I > 0)
            {
                const double Turn = Problem.MaxTurnPerSecond * Problem.Step + 1e-9;
                bWithinTurn &= FMath::Abs(Path.Samples[I].Coords.Beta - Path.Samples[I - 1].Coords.Beta) <= Turn &&
                               FMath::Abs(FMath::UnwindRadians(Path.Samples[I].Coords.Phi - Path.Samples[I - 1].Coords.Phi)) <= Turn;
            }
        }
        TestTrue(TEXT("the route rises over the block in time"), bSafe);
        TestTrue(TEXT("every step within the turn limit"), bWithinTurn);
        Problem.MaxTurnPerSecond = FMath::DegreesToRadians(5.0);
        const FPath Slow = Plan(Wall, Problem);
        TestTrue(TEXT("too slow a camera cannot rise in time: no route, blocked at 1 s"), !Slow.Error.IsEmpty() && FMath::IsNearlyEqual(Slow.BlockedAt, 1.0, 0.01));
    }
    {
        FCheckModel Model;
        Model.Frames = 20;
        Model.Judge = [](int32 Frame, int32 Drift) {
            FVerdict V;
            V.bSafe = !(Frame == 7 && Drift >= 1);
            V.Kind = V.bSafe ? FString() : TEXT("occluded");
            return V;
        };
        Model.Drift = 0;
        const FCheck On = Check(Model);
        TestTrue(TEXT("on time the play is safe, the search exhausted"), On.Error.IsEmpty() && On.bSafe && On.bExhausted);
        Model.Drift = 2;
        const FCheck Late = Check(Model);
        TestTrue(TEXT("a frame late at frame 7 is found"), !Late.bSafe && Late.Trace.Num() == 8 && Late.Trace.Last().Frame == 7 && Late.Trace.Last().Drift == 1);
        TestEqual(TEXT("the failure says what"), Late.Failure.Kind, FString(TEXT("occluded")));
        Model.Judge = [](int32 Frame, int32 Drift) {
            FVerdict V;
            V.bSafe = !(Frame == 1 && Drift >= 2);
            return V;
        };
        TestTrue(TEXT("two frames of drift cannot be reached by frame 1 (one a frame): safe"), Check(Model).bSafe);
        // Judged frames 100 apart (a gap between two cuts): the drift goes on moving through the frames played between.
        Model.Steps.Init(1, 19);
        Model.Steps[0] = 100;
        const FCheck Gap = Check(Model);
        TestTrue(TEXT("across a 100-frame gap two frames of drift are reached"), !Gap.bSafe && Gap.Trace.Num() == 2 && Gap.Trace.Last().Drift == 2);
        Model.Steps.Reset();
        // A search stopped at its limit before the frame that fails has no witness, and is no proof either.
        Model.Judge = [](int32 Frame, int32) {
            FVerdict V;
            V.bSafe = Frame < 19;
            return V;
        };
        Model.MaxStates = 10;
        const FCheck Short = Check(Model);
        TestTrue(TEXT("a search stopped short is neither safe nor a failing play"), !Short.bExhausted && !Short.bSafe && Short.Trace.Num() == 0 && Short.Error.IsEmpty());
        Model.MaxStates = 1 << 20;
        TestTrue(TEXT("searched through, the last frame's failure is found"), Check(Model).Trace.Num() == 20);
    }
    {
        // The region the planner's clearance is built for is the times it judges: a second split in steps of at most 0.6 s
        // is sampled at 0, 0.5 and 1 s (not 0 and 0.6).
        FProblem Sampled;
        Sampled.Seconds = 1.0;
        Sampled.Step = 0.6;
        const TArray<double> Times = SampleTimes(Sampled);
        TestTrue(TEXT("sampled at 0, 0.5 and 1 s"), Times.Num() == 3 && FMath::IsNearlyEqual(Times[1], 0.5) && FMath::IsNearlyEqual(Times[2], 1.0));
        TestEqual(TEXT("three layers of 13 by 15 grid states"), GridStates(Sampled), int64(3 * 13 * 15));
        Sampled.Seconds = 600.0;
        Sampled.Step = 0.05;
        TestTrue(TEXT("ten minutes in twentieths of a second is over the planning bound"), GridStates(Sampled) > MaxGridStates);
    }
    return true;
}
#endif
