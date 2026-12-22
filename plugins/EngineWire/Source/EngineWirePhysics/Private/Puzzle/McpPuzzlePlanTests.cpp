// Copyright (c) 2025 EngineWire Contributors
//
// Known answers for the puzzle's planner and generator (McpPuzzlePlan.h), each under one deadline as a call runs them.
//   Planning: a gate a crate on its plate opens is planned in two steps (shove, walk), proven shortest and replayed;
//   without the crate the goal and the gate are the conflict, shrunk to a minimal one; a conflict whose shrinking ran
//   out of time is not called minimal, and a deadline already passed answers timeout, not a verdict.
//   Generation: every seed over a range places a puzzle whose proven-shortest plan replays and needs its gate; a request
//   no placement satisfies is unplaceable (its rules named, minimal), counts with no place at all are named as such,
//   one whose deadline passed is a timeout, and the
//   report of either says so, not that the puzzle is unsolvable, and names no conflict or reach of a solve never run.
//   Ways: a gate between a hub and one of two rooms on the same edge of it would stand its wall in the other room's
//   way, so no gate is placed there; a row's gates stand in no other platform's way; a crate on the far top between its
//   near edge and where the body comes down is in the jump's way when the arc passes lower than its top.
//   Jump reasons: a jump coming down too near the far top's side is refused for the side; one also too long to make is
//   refused as too far, the first reason it fails, not for the side.

#include "Puzzle/McpPuzzlePlan.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPuzzlePlanningTest, "EngineWire.Physics.Puzzle.Planning", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPuzzleGenerationTest, "EngineWire.Physics.Puzzle.Generation", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPuzzleWaysTest, "EngineWire.Physics.Puzzle.Ways", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPuzzleJumpReasonsTest, "EngineWire.Physics.Puzzle.JumpReasons", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpPuzzle
{
namespace
{
FPlatform PlanBox(const TCHAR* Name, double X0, double X1, double Top, double Y0 = 0.0, double Y1 = 400.0)
{
    FPlatform P;
    P.Name = Name, P.Min = FVector2D(X0, Y0), P.Max = FVector2D(X1, Y1), P.Top = Top;
    return P;
}

FSpec PlanGatePuzzle(bool bCrate)
{
    FSpec S;
    S.Platforms = {PlanBox(TEXT("A"), 0.0, 400.0, 0.0), PlanBox(TEXT("B"), 400.0, 800.0, 0.0)};
    S.Start = 0, S.Goal = 1, S.Horizon = 6;
    if (bCrate)
    {
        S.Crates = {FCrate{TEXT("Crate1"), 0}};
    }
    S.Plates = {FPlate{TEXT("Plate1"), 0}};
    FGate G;
    G.Name = TEXT("Gate1"), G.A = 0, G.B = 1, G.Plates = {0};
    S.Gates = {G};
    return S;
}

/** A row of three platforms edge to edge and a ledge one jump off its end, the goal. */
FSpec PlanRow()
{
    FSpec Row;
    Row.Platforms = {PlanBox(TEXT("A"), 0.0, 400.0, 0.0), PlanBox(TEXT("B"), 400.0, 800.0, 0.0), PlanBox(TEXT("C"), 800.0, 1200.0, 0.0), PlanBox(TEXT("D"), 1350.0, 1750.0, 0.0)};
    Row.Start = 0, Row.Goal = 3, Row.Horizon = 10, Row.BudgetSeconds = 15.0;
    return Row;
}
} // namespace
} // namespace McpPuzzle

bool FMcpPuzzlePlanningTest::RunTest(const FString& Parameters)
{
    using namespace McpPuzzle;
    using McpPhysicsLatent::FDeadline;
    const FSpec Gate = PlanGatePuzzle(true);
    const FMoves GateMoves = MovesOf(Gate);
    const FPlan Open = Solve(Gate, GateMoves, FDeadline(10.0));
    TestTrue(TEXT("the gate puzzle is solvable, proven shortest and replayed"), Open.Verdict == FPlan::Solvable && Open.bReplayed && Open.bOptimal);
    TestEqual(TEXT("in two steps"), Open.Steps.Num(), 2);
    if (Open.Steps.Num() == 2)
    {
        TestTrue(TEXT("shove, then walk: ") + Describe(Gate, Open.Steps[0]) + TEXT("; ") + Describe(Gate, Open.Steps[1]),
                 Open.Steps[0].Kind == FAction::Shove && Open.Steps[0].bToPlate && Open.Steps[1].Kind == FAction::Walk);
        FString Why;
        TArray<FAction> Skip = Open.Steps;
        Skip.RemoveAt(0, 1);
        TestFalse(TEXT("walking through the shut gate fails the replay"), Replay(Gate, GateMoves, Skip, Why));
    }
    const FSpec Shut = PlanGatePuzzle(false);
    const FMoves ShutMoves = MovesOf(Shut);
    const FPlan Stuck = Solve(Shut, ShutMoves, FDeadline(10.0));
    TestTrue(TEXT("with no crate it is unsolvable"), Stuck.Verdict == FPlan::Unsolvable);
    TestTrue(TEXT("the goal and the gate conflict"), Stuck.Conflict.Contains(TEXT("goal")) && Stuck.Conflict.Contains(TEXT("gate:Gate1")) && Stuck.Conflict.Num() == 2);
    TestTrue(TEXT("and every step of shrinking it finished, so it is minimal"), Stuck.bMinimal);
    TestEqual(TEXT("with every gate open the body would reach both platforms"), Stuck.Reachable.Num(), 2);
    const FShrunk Unshrunk = Shrink(Program(Shut, ShutMoves), {TEXT("goal"), TEXT("gate(0)")}, FDeadline(0.0));
    TestTrue(TEXT("a conflict whose shrinking had no time left keeps every assumption and is not minimal"), !Unshrunk.bMinimal && Unshrunk.Core.Num() == 2);
    const FPlan Late = Solve(Shut, ShutMoves, FDeadline(0.0));
    TestTrue(TEXT("a deadline already passed answers timeout, not a verdict"), Late.Verdict == FPlan::Timeout && Late.Conflict.Num() == 0);
    return true;
}

bool FMcpPuzzleGenerationTest::RunTest(const FString& Parameters)
{
    using namespace McpPuzzle;
    using McpPhysicsLatent::FDeadline;
    const FSpec Row = PlanRow();
    const FMoves RowMoves = MovesOf(Row);
    int32 Made = 0;
    for (int32 Seed = 1; Seed <= 6; ++Seed)
    {
        FSpec Each = Row;
        FAsk Ask;
        Ask.Crates = 1, Ask.Plates = 1, Ask.Gates = 1, Ask.Seed = Seed;
        const FGenerated G = Generate(Each, RowMoves, Ask, FDeadline(15.0));
        if (!TestTrue(FString::Printf(TEXT("seed %d places its elements (%s)"), Seed, *G.Why), G.Outcome == FGenerated::Placed))
        {
            continue;
        }
        TestTrue(FString::Printf(TEXT("seed %d: its plan is proven shortest and replays"), Seed), G.Plan.Verdict == FPlan::Solvable && G.Plan.bOptimal && G.Plan.bReplayed);
        FSpec Ungated = Each;
        Ungated.Gates.Reset();
        const FPlan Free = Solve(Ungated, RowMoves, FDeadline(15.0));
        TestTrue(FString::Printf(TEXT("seed %d needs its gate"), Seed), Free.Verdict == FPlan::Solvable && Free.Steps.Num() < G.Plan.Steps.Num());
        Made += G.Plan.Verdict == FPlan::Solvable ? 1 : 0;
    }
    TestEqual(TEXT("every seed made a solvable puzzle"), Made, 6);

    // nine plates on four platforms: no placement, and the search's report says so
    FAsk Crowded;
    Crowded.Crates = 1, Crowded.Plates = 9, Crowded.Gates = 1;
    const FSearch Packed = Search(Row, true, Crowded);
    FString Code;
    TestEqual(TEXT("nine plates are unplaceable"), VerdictOf(Packed, Code), FString(TEXT("unplaceable")));
    TestEqual(TEXT("refused as such by a compile"), Code, FString(TEXT("PUZZLE_UNPLACEABLE")));
    TestTrue(TEXT("the rules in conflict are named, and minimal"), Packed.Made.Conflict.Num() > 0 && Packed.Made.bMinimal);
    const TSharedPtr<FJsonObject> Out = Report(Packed);
    TestEqual(TEXT("its report's verdict"), Out->GetStringField(TEXT("verdict")), FString(TEXT("unplaceable")));
    TestFalse(TEXT("no conflict of a solve never run"), Out->HasField(TEXT("conflict")) || Out->HasField(TEXT("reachableAtMost")) || Out->HasField(TEXT("neverReached")));
    const TSharedPtr<FJsonObject> Gen = Out->GetObjectField(TEXT("generated"));
    TestTrue(TEXT("what the body reaches with no elements is under generated"), Gen.IsValid() && Gen->GetArrayField(TEXT("reachableWithoutElements")).Num() == 4);
    TestTrue(TEXT("and the time spent is reported"), Out->HasField(TEXT("wallSeconds")) && Out->GetNumberField(TEXT("wallSeconds")) >= Out->GetNumberField(TEXT("solveSeconds")) - 0.01);

    // a gate with no plate to open it has no place whatever the rules: the counts are named, not a rule
    FSpec Bare = Row;
    FAsk Plateless;
    Plateless.Crates = 1, Plateless.Plates = 0, Plateless.Gates = 1;
    const FGenerated Nowhere = Generate(Bare, RowMoves, Plateless, FDeadline(15.0));
    TestTrue(TEXT("a gate with no plate is unplaceable, with no rule in conflict"), Nowhere.Outcome == FGenerated::Unplaceable && Nowhere.Conflict.Num() == 0 && Nowhere.bMinimal);
    TestTrue(TEXT("and the counts are named as the reason"), Nowhere.Why.Contains(TEXT("cannot be placed on these platforms")));

    // a deadline that passed before the first placement was found is a timeout
    FSpec Hurried = Row;
    const FGenerated Late = Generate(Hurried, RowMoves, FAsk(), FDeadline(0.0));
    TestTrue(TEXT("a passed deadline is a timeout, not unplaceable"), Late.Outcome == FGenerated::Timeout && Late.Conflict.Num() == 0);
    FSpec Rushed = Row;
    Rushed.BudgetSeconds = 0.0;
    const FSearch Timed = Search(Rushed, true, FAsk());
    TestEqual(TEXT("and its verdict says so"), VerdictOf(Timed, Code), FString(TEXT("timeout")));
    TestEqual(TEXT("refused as a timeout by a compile"), Code, FString(TEXT("PUZZLE_TIMEOUT")));
    return true;
}

bool FMcpPuzzleWaysTest::RunTest(const FString& Parameters)
{
    using namespace McpPuzzle;
    using McpPhysicsLatent::FDeadline;
    // a hub with two rooms on its +X edge: a wall shutting one room off spans the hub's whole edge, the other room's too
    FSpec Hub;
    Hub.Platforms = {PlanBox(TEXT("Hub"), 0.0, 400.0, 0.0, 0.0, 1000.0), PlanBox(TEXT("B"), 400.0, 800.0, 0.0, 0.0, 300.0), PlanBox(TEXT("C"), 400.0, 800.0, 0.0, 500.0, 1000.0)};
    Hub.Start = 0, Hub.Goal = 1, Hub.Horizon = 8;
    TestEqual(TEXT("the wall between the hub and B stands in C's way"), WallMeets(Hub, 0, 1), 2);
    TestEqual(TEXT("the wall between the hub and C stands in B's way"), WallMeets(Hub, 0, 2), 1);
    FAsk OneGate;
    OneGate.Crates = 1, OneGate.Plates = 1, OneGate.Gates = 1;
    const FGenerated Hubbed = Generate(Hub, MovesOf(Hub), OneGate, FDeadline(15.0));
    TestTrue(FString::Printf(TEXT("so no gate is placed on the hub (%s)"), *Hubbed.Why), Hubbed.Outcome == FGenerated::Unplaceable);
    const FSpec Row = PlanRow();
    TestTrue(TEXT("a row's gates stand in no other platform's way"), WallMeets(Row, 0, 1) < 0 && WallMeets(Row, 1, 2) < 0 && WallMeets(Row, 2, 3) < 0);

    // C to D over 1.5 m: a crate at D's middle lies before where the body comes down, under an arc lower than its top
    FSpec Gap;
    Gap.Platforms = {PlanBox(TEXT("C"), 0.0, 400.0, 0.0), PlanBox(TEXT("D"), 550.0, 950.0, 0.0)};
    Gap.Crates = {FCrate{TEXT("Crate1"), 1}};
    const FMoves GapMoves = MovesOf(Gap);
    const FJump& Over = GapMoves.Jump[1];
    const FVector Middle(750.0, 200.0, 0.5 * Gap.CrateCm + 1.0);
    TestTrue(FString::Printf(TEXT("C to D is proven, coming down %.0f cm past D's edge, beyond the crate (160 to 240)"), Over.Land.Lo),
             Over.Reach == EReach::All && Over.Land.Lo - Gap.Body.Radius > 240.0);
    TestTrue(TEXT("a crate in D's middle is in its way"), CrateInWay(Gap, GapMoves, 0, 1, false, Middle));
    TestTrue(TEXT("one at D's far side, behind where it lands, is not"), !CrateInWay(Gap, GapMoves, 0, 1, false, FVector(910.0, 360.0, Middle.Z)));
    TestTrue(TEXT("so the crate on D shuts the jump in the plan's facts"), CrateBlocks(Gap, GapMoves, 0, 1, false, 0, 1));
    TestTrue(TEXT("under the name the planning rules read"), Program(Gap, GapMoves).Contains(TEXT("jcrate(0,1,0,pl(1)).")));
    Gap.Start = 0, Gap.Goal = 1, Gap.Horizon = 4;
    const FPlan Shut = Solve(Gap, GapMoves, FDeadline(10.0));
    TestTrue(TEXT("and the planner finds no way to D past it"), Shut.Verdict == FPlan::Unsolvable && Shut.Conflict.Num() == 1 && Shut.Conflict.Contains(TEXT("goal")));
    return true;
}

bool FMcpPuzzleJumpReasonsTest::RunTest(const FString& Parameters)
{
    using namespace McpPuzzle;
    // B faces only the last 50 cm of A's edge: a jump across comes down on that span's middle line, 25 cm inside B's
    // side, less than the capsule with its margins (44 cm), though 1.5 m is a jump the engine's Character makes
    FSpec Near;
    Near.Platforms = {PlanBox(TEXT("A"), 0.0, 400.0, 0.0), PlanBox(TEXT("B"), 550.0, 950.0, 0.0, 350.0, 750.0)};
    const FMoves NearMoves = MovesOf(Near);
    const FJump& Edge = NearMoves.Jump[1];
    TestTrue(FString::Printf(TEXT("over 1.5 m the jump is refused for B's side (%s)"), *Edge.Why), Edge.Reach == EReach::None && Edge.Why.Contains(TEXT("inside B's side")));
    // the same corner of B 6 m away: no launch makes it, and that stays the reason, though it would come down by the side
    FSpec Far = Near;
    Far.Platforms[1] = PlanBox(TEXT("B"), 1000.0, 1400.0, 0.0, 350.0, 750.0);
    const FMoves FarMoves = MovesOf(Far);
    const FJump& Long = FarMoves.Jump[1];
    TestTrue(FString::Printf(TEXT("over 6 m it is refused as too far, not for the side (%s)"), *Long.Why),
             Long.Reach == EReach::None && Long.Why.Contains(TEXT("short")) && !Long.Why.Contains(TEXT("side")));
    return true;
}
#endif
