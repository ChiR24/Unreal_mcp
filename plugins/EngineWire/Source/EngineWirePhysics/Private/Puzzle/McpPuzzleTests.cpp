// Copyright (c) 2025 EngineWire Contributors
//
// Known answers for the puzzle's proofs and planner (McpPuzzle.h).
//   Jumps: a proven jump's one launch speed and takeoff point carry every sampled body of the box (an arc stepped in
//   time, not the closed form) over the far edge rising and down with its whole capsule on the far top, after a run-up
//   that fits; a gap no body in the box can clear is not proven, and one only the strongest clear is partial.
//   Bridges: a level plank rests flat with the overlap its length leaves; one too short is refused.
//   Planning: a gate a crate on its plate opens is planned in two steps (shove, walk) and replayed; without the crate
//   the goal and the gate are named as the conflict; every generated puzzle over a seed range is solvable, needs its
//   elements and replays.

#include "Puzzle/McpPuzzle.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Math/RandomStream.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPuzzleTest, "EngineWire.Physics.Puzzle", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
using namespace McpPuzzle;

FPlatform PuzzleBox(const TCHAR* Name, double X0, double X1, double Top, double Y1 = 400.0)
{
    FPlatform P;
    P.Name = Name, P.Min = FVector2D(X0, 0.0), P.Max = FVector2D(X1, Y1), P.Top = Top;
    return P;
}

/** Every sampled body of the box, launched at J's speed from BackCm behind the edge, clears and lands as proven. */
bool CarriesAll(FAutomationTestBase& Test, const FBody& Body, const FJump& Jump, double Dist, double Rise, double Room, double Depth)
{
    FRandomStream Random(7);
    const double V = Jump.LaunchSpeed, U = Jump.BackCm + Dist, R = Body.Radius + Body.MarginCm;
    if (Jump.BackCm + V * V / (2.0 * Body.Accel.Lo) > Room + 1e-6)
    {
        Test.AddError(TEXT("the run-up does not fit behind the takeoff point"));
        return false;
    }
    for (int32 K = 0; K < 2000; ++K)
    {
        const double J = FMath::Lerp(Body.Jump.Lo, Body.Jump.Hi, K < 4 ? double(K & 1) : Random.FRand());
        const double G = FMath::Lerp(Body.Gravity.Lo, Body.Gravity.Hi, K < 4 ? double(K >> 1) : Random.FRand());
        auto Z = [J, G](double T) { return J * T - 0.5 * G * T * T; };
        // over the far edge: the capsule's leading side reaches it at or above the far top
        if (Z((U - R) / V) < Rise - 1e-6)
        {
            Test.AddError(FString::Printf(TEXT("J %.2f g %.2f meets the far edge below its top"), J, G));
            return false;
        }
        // down: stepped until the arc falls back through the far top
        double T = J / G;
        while (Z(T) >= Rise)
        {
            T += 1e-5;
        }
        const double Land = V * T;
        if (Land < U + R - 0.05 || Land > U + Depth - R + 0.05)
        {
            Test.AddError(FString::Printf(TEXT("J %.2f g %.2f lands %.2f cm out, outside [%.2f, %.2f]"), J, G, Land, U + R, U + Depth - R));
            return false;
        }
    }
    return true;
}

FSpec GatePuzzle(bool bCrate)
{
    FSpec S;
    S.Platforms = {PuzzleBox(TEXT("A"), 0.0, 400.0, 0.0), PuzzleBox(TEXT("B"), 400.0, 800.0, 0.0)};
    S.Start = 0, S.Goal = 1, S.Horizon = 6, S.BudgetSeconds = 10.0;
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
} // namespace

bool FMcpPuzzleTest::RunTest(const FString& Parameters)
{
    // jumps over a box of bodies
    FBody Body;
    Body.Jump = FInterval(400.0, 440.0), Body.Gravity = FInterval(950.0, 1000.0), Body.Speed = FInterval(580.0, 620.0);
    const FJump Flat = JumpOf(Body, 200.0, 0.0, 600.0, 400.0);
    TestTrue(TEXT("a 2 m level gap is proven"), Flat.Reach == EReach::All);
    TestTrue(TEXT("its launch speed is one every body has"), Flat.LaunchSpeed <= Body.Speed.Lo && Flat.Band.Lo <= Flat.BackCm && Flat.BackCm <= Flat.Band.Hi);
    CarriesAll(*this, Body, Flat, 200.0, 0.0, 600.0, 400.0);
    const FJump Up = JumpOf(Body, 120.0, 60.0, 600.0, 400.0);
    TestTrue(TEXT("a 1.2 m gap up 60 cm is proven"), Up.Reach == EReach::All);
    CarriesAll(*this, Body, Up, 120.0, 60.0, 600.0, 400.0);
    TestTrue(TEXT("a 6 m gap is not"), JumpOf(Body, 600.0, 0.0, 600.0, 400.0).Reach == EReach::None);
    TestTrue(TEXT("a rise only the strongest jump clears is partial"), JumpOf(Body, 60.0, 0.5 * 430.0 * 430.0 / 1000.0 - 1.0, 600.0, 400.0).Reach == EReach::Some);
    TestTrue(TEXT("a rise no jump clears is not"), JumpOf(Body, 60.0, 110.0, 600.0, 400.0).Reach == EReach::None);

    // what a jump flies over: a level platform between two others (room for a crate on it), and a pit
    FSpec Row3;
    Row3.Platforms = {PuzzleBox(TEXT("A"), 0.0, 400.0, 0.0), PuzzleBox(TEXT("B"), 400.0, 800.0, 0.0), PuzzleBox(TEXT("C"), 800.0, 1200.0, 0.0)};
    const FMoves Row3Moves = MovesOf(Row3);
    TestTrue(TEXT("A to C over B is not proven: a crate on B is in the way"), Row3Moves.Jump[2].Reach == EReach::None && Row3Moves.Jump[2].Over == 1);
    Row3.Platforms[1].Top = -300.0;
    const FMoves PitMoves = MovesOf(Row3);
    TestTrue(TEXT("A to C over a pit is proven"), PitMoves.Jump[2].Reach == EReach::All && PitMoves.Jump[2].Over < 0);
    CarriesAll(*this, Row3.Body, PitMoves.Jump[2], 400.0, 0.0, 400.0, 400.0);
    TestTrue(TEXT("and passes through a gate's wall between the pit and C"), Crosses(Row3, PitMoves, 0, 2, false, 1, 2));
    TestFalse(TEXT("but not through the walls of its own pair"), Crosses(Row3, PitMoves, 0, 2, false, 2, 0));

    // a level bridge over 2 m
    FSpec Span;
    Span.Platforms = {PuzzleBox(TEXT("A"), 0.0, 400.0, 0.0), PuzzleBox(TEXT("B"), 600.0, 1000.0, 0.0)};
    const FBridgeFit Level = BridgeOf(Span, 0, 1, 300.0);
    TestTrue(TEXT("a 3 m plank fits a 2 m level gap"), Level.bFits);
    TestTrue(TEXT("it rests flat"), Level.PitchDeg.Lo <= 0.0 && Level.PitchDeg.Hi >= 0.0 && Level.PitchDeg.Hi - Level.PitchDeg.Lo < 1e-6);
    TestTrue(TEXT("with the overlap its length leaves"), Level.Overlap.Lo >= 300.0 - 200.0 - 4.0 - 1e-9 && Level.Overlap.Hi <= 300.0 - 200.0 + 4.0 + 1e-9);
    TestFalse(TEXT("a 2.1 m plank does not"), BridgeOf(Span, 0, 1, 210.0).bFits);
    Span.Platforms.Add(PuzzleBox(TEXT("Post"), 450.0, 550.0, -300.0, 250.0));
    TestFalse(TEXT("nor one that would come down on a post in the gap"), BridgeOf(Span, 0, 1, 300.0).bFits);
    Span.Platforms.Pop();
    Span.Platforms[1].Top = 60.0;
    const FBridgeFit Rising = BridgeOf(Span, 0, 1, 300.0);
    TestTrue(TEXT("one up 60 cm rests nose up"), Rising.bFits && Rising.PitchDeg.Lo > 16.0 && Rising.PitchDeg.Hi < 17.2);

    // a gate opened by a crate on its plate
    FSpec Gate = GatePuzzle(true);
    const FPlan Open = Solve(Gate, MovesOf(Gate));
    TestTrue(TEXT("the gate puzzle is solvable"), Open.Verdict == FPlan::Solvable && Open.bReplayed && Open.bOptimal);
    TestEqual(TEXT("in two steps"), Open.Steps.Num(), 2);
    if (Open.Steps.Num() == 2)
    {
        TestTrue(TEXT("shove, then walk: ") + Describe(Gate, Open.Steps[0]) + TEXT("; ") + Describe(Gate, Open.Steps[1]), Open.Steps[0].Kind == FAction::Shove && Open.Steps[0].bToPlate && Open.Steps[1].Kind == FAction::Walk);
    }
    FString Why;
    TArray<FAction> Skip = Open.Steps;
    Skip.RemoveAt(0, 1);
    TestFalse(TEXT("walking through the shut gate fails the replay"), Replay(Gate, MovesOf(Gate), Skip, Why));
    FSpec Bare = GatePuzzle(false);
    const FPlan Shut = Solve(Bare, MovesOf(Bare));
    TestTrue(TEXT("with no crate it is unsolvable"), Shut.Verdict == FPlan::Unsolvable);
    TestTrue(TEXT("and the goal and the gate conflict"), Shut.Conflict.Contains(TEXT("goal")) && Shut.Conflict.Contains(TEXT("gate:Gate1")) && Shut.Conflict.Num() == 2);

    // generated puzzles on a row of three platforms and a ledge one jump off the end
    FSpec Row;
    Row.Platforms = {PuzzleBox(TEXT("A"), 0.0, 400.0, 0.0), PuzzleBox(TEXT("B"), 400.0, 800.0, 0.0), PuzzleBox(TEXT("C"), 800.0, 1200.0, 0.0), PuzzleBox(TEXT("D"), 1350.0, 1750.0, 0.0)};
    Row.Start = 0, Row.Goal = 3, Row.Horizon = 10, Row.BudgetSeconds = 15.0;
    const FMoves RowMoves = MovesOf(Row);
    int32 Made = 0;
    for (int32 Seed = 1; Seed <= 6; ++Seed)
    {
        FSpec Each = Row;
        FAsk Ask;
        Ask.Crates = 1, Ask.Plates = 1, Ask.Gates = 1, Ask.Seed = Seed;
        const FGenerated G = Generate(Each, RowMoves, Ask);
        if (!TestTrue(FString::Printf(TEXT("seed %d places its elements"), Seed), G.bOk))
        {
            continue;
        }
        const FPlan P = Solve(Each, RowMoves);
        TestTrue(FString::Printf(TEXT("seed %d is solvable and replays"), Seed), P.Verdict == FPlan::Solvable && P.bReplayed);
        FSpec Open2 = Each;
        Open2.Gates.Reset();
        const FPlan Free = Solve(Open2, RowMoves);
        TestTrue(FString::Printf(TEXT("seed %d needs its gate"), Seed), Free.Verdict == FPlan::Solvable && Free.Steps.Num() < P.Steps.Num());
        Made += P.Verdict == FPlan::Solvable ? 1 : 0;
    }
    TestEqual(TEXT("every seed made a solvable puzzle"), Made, 6);
    FSpec Crowded = Row;
    FAsk Too;
    Too.Crates = 1, Too.Plates = 9, Too.Gates = 1;
    const FGenerated None = Generate(Crowded, RowMoves, Too);
    TestTrue(TEXT("nine plates do not fit and the rules in conflict are named"), !None.bOk && None.Conflict.Num() > 0);
    return true;
}
#endif
