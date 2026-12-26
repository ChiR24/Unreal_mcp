// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Sequence/Coverage/McpCoverage.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "CineCameraActor.h"
#include "Domains/Sequence/Cinematics/McpSeqCine.h"
#include "Domains/Sequence/Coverage/McpCoverageScene.h"
#include "Domains/Sequence/Coverage/McpCoverageWrite.h"
#include "Domains/Sequence/Planner/McpAutoEditPose.h"
#include "Foundation/Solvers/CpSat/McpCpSat.h"
#include "LevelSequence.h"
#include "Misc/AutomationTest.h"
#include "PreviewScene.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpCoverageSolveTest, "EngineWire.Sequence.Coverage",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The set cover on small instances with known answers: one setup that covers everything beats a setup per beat when
// setups cost; among edits of equal cost the one with the fewest cuts; the side of the line holds across beats; a cut
// the rules forbid is never made; an edit that would have to cross is infeasible; a beat no setup covers is named.
bool FMcpCoverageSolveTest::RunTest(const FString&)
{
    using namespace McpCoverage;
    FString Why;
    if (!McpCpSat::Available(Why))
    {
        AddError(FString::Printf(TEXT("CP-SAT unavailable: %s"), *Why));
        return false;
    }
    // A beat over ticks [0, 24) is judged at its first tick, its middle (12, not 11.5) and its last (23).
    FBeat Beat;
    Beat.Start = FFrameNumber(0);
    Beat.End = FFrameNumber(24);
    TestTrue(TEXT("a beat starts on its first tick"), BeatTimeAt(Beat, 0.0) == FFrameTime(FFrameNumber(0)));
    TestTrue(TEXT("a beat's middle is half way from its start to its end"), BeatTimeAt(Beat, 0.5) == FFrameTime(FFrameNumber(12)));
    TestTrue(TEXT("a beat ends on the tick before the next one starts"), BeatTimeAt(Beat, 1.0) == FFrameTime(FFrameNumber(23)));
    // A display frame plays in a tick range when its own tick lies in it: at 24000 ticks a second and 24 fps a frame is
    // 1000 ticks, so [0, 1000) plays frame 0 alone, [10, 30) none and [500, 2500) frames 1 and 2.
    using McpAutoEdit::ShownFrom;
    const FFrameRate Ticks(24000, 1), Display(24, 1);
    TestEqual(TEXT("a range from a frame's own tick plays it"), ShownFrom(FFrameNumber(0), Ticks, Display), int64(0));
    TestEqual(TEXT("and stops before the next frame's tick"), ShownFrom(FFrameNumber(1000), Ticks, Display), int64(1));
    TestEqual(TEXT("a range between two frames' ticks plays none"), ShownFrom(FFrameNumber(30), Ticks, Display) - ShownFrom(FFrameNumber(10), Ticks, Display), int64(0));
    TestEqual(TEXT("a range from half a frame plays from the next whole one"), ShownFrom(FFrameNumber(500), Ticks, Display), int64(1));
    TestEqual(TEXT("up to the frame whose tick its end passes"), ShownFrom(FFrameNumber(2500), Ticks, Display), int64(3));
    const auto Solve = [&](const FCoverModel& Model, FCoverPlan& Plan, FString& Code) { return SolveCover(Model, Plan, Code, Why); };
    FString Code;
    {
        FCoverModel M;
        M.Beats = 3;
        M.Setups = 4;
        M.SetupCost = 1.0;
        for (int32 B = 0; B < 3; ++B)
        {
            M.Covers.Add({B, 0, 0.5, 0});
            M.Covers.Add({B, B + 1, 0.0, 0});
        }
        FCoverPlan Plan;
        TestTrue(TEXT("set cover solves"), Solve(M, Plan, Code));
        TestEqual(TEXT("one setup covers all three beats (2.5 against 3)"), Plan.Used.Num(), 1);
        TestTrue(TEXT("optimal"), Plan.bOptimal && FMath::IsNearlyEqual(Plan.Objective, 2.5, 1e-6));
        M.SetupCost = 0.2;
        TestTrue(TEXT("cheap setups solve"), Solve(M, Plan, Code));
        TestEqual(TEXT("cheap setups: one per beat (0.6 against 1.7)"), Plan.Used.Num(), 3);
    }
    {
        // A two-shot (0) that frames beats 0, 1, 3 and 4 as well as a close single (1) frames 0, 2 and 4: every edit on
        // the two costs the same, and the one kept holds the two-shot rather than cutting to the single and back.
        FCoverModel M;
        M.Beats = 5;
        M.Setups = 2;
        M.SetupCost = 1.0;
        for (const int32 B : {0, 1, 3, 4})
        {
            M.Covers.Add({B, 0, 0.0, 0});
        }
        for (const int32 B : {0, 2, 4})
        {
            M.Covers.Add({B, 1, 0.0, 0});
        }
        FCoverPlan Plan;
        TestTrue(TEXT("tied edits solve"), Solve(M, Plan, Code));
        TestTrue(TEXT("the fewest cuts: two-shot, two-shot, single, two-shot, two-shot"), Plan.Setup == TArray<int32>({0, 0, 1, 0, 0}));
        TestTrue(TEXT("the objective is the edit's cost alone"), Plan.bOptimal && FMath::IsNearlyEqual(Plan.Objective, 2.0, 1e-6));
    }
    {
        FCoverModel M;
        M.Beats = 2;
        M.Setups = 4;
        M.SetupCost = 0.0;
        M.Covers = {{0, 0, 0.0, 1}, {0, 1, 0.4, -1}, {1, 2, 0.0, -1}, {1, 3, 0.5, 1}};
        FCoverPlan Plan;
        TestTrue(TEXT("sides solve"), Solve(M, Plan, Code));
        TestTrue(TEXT("one side of the line throughout: setups 1 and 2"), Plan.Setup == TArray<int32>({1, 2}) && Plan.Side == -1);
    }
    {
        FCoverModel M;
        M.Beats = 2;
        M.Setups = 3;
        M.SetupCost = 0.0;
        M.Covers = {{0, 0, 0.0, 0}, {0, 1, 0.3, 0}, {1, 2, 0.0, 0}};
        M.CutAllowed = [](int32 B, int32 From, int32 To) { return !(B == 0 && From == 0 && To == 2); };
        FCoverPlan Plan;
        TestTrue(TEXT("cuts solve"), Solve(M, Plan, Code));
        TestTrue(TEXT("the forbidden cut is not made"), Plan.Setup == TArray<int32>({1, 2}) && Plan.ForbiddenCuts == 1);
    }
    {
        FCoverModel M;
        M.Beats = 2;
        M.Setups = 2;
        M.Covers = {{0, 0, 0.0, 1}, {1, 1, 0.0, -1}};
        FCoverPlan Plan;
        TestFalse(TEXT("crossing the line is infeasible"), Solve(M, Plan, Code));
        TestEqual(TEXT("INFEASIBLE"), Code, FString(TEXT("INFEASIBLE")));
    }
    {
        FCoverModel M;
        M.Beats = 2;
        M.Setups = 1;
        M.Covers = {{0, 0, 0.0, 0}};
        FCoverPlan Plan;
        TestFalse(TEXT("an uncovered beat"), Solve(M, Plan, Code));
        TestTrue(TEXT("NO_COVERAGE names beat 1"), Code == TEXT("NO_COVERAGE") && Plan.Uncovered == TArray<int32>({1}));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreserveCameraOwnership, "EngineWire.Preservation.CameraOwnership",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A camera a person named as a run names its own is never taken for one the run may replace.
bool FMcpPreserveCameraOwnership::RunTest(const FString&)
{
    using namespace McpCoverage::CoverageReplace;
    FPreviewScene Preview;
    UWorld* World = Preview.GetWorld();
    ACineCameraActor* Camera = World->SpawnActor<ACineCameraActor>();
    if (!TestNotNull(TEXT("camera"), Camera)) return false;
    Camera->SetActorLabel(TEXT("Audit_1"));
    ULevelSequence* Sequence = NewObject<ULevelSequence>();
    Sequence->Initialize();
    const FGuid Binding = McpSequenceCinematics::ResolveOrCreateBinding(Sequence, Camera);
    TestTrue(TEXT("camera bound"), Binding.IsValid());
    TestTrue(TEXT("numbered manual camera protected"), Earlier(*Sequence, *World, TEXT("Audit")).IsEmpty());
    Camera->Tags.Add(CameraOwner(*Sequence, *Camera));
    TestTrue(TEXT("generated binding recognized"), Earlier(*Sequence, *World, TEXT("Audit")).Contains(Camera));
    return true;
}
#endif
