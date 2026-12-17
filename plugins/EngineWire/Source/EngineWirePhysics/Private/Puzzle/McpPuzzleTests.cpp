// Copyright (c) 2025 EngineWire Contributors
//
// Known answers for the puzzle's jump and bridge proofs (McpPuzzle.h), each jump checked against a flight stepped as
// CharacterMovement's PhysFalling steps one: frames of uneven length split into steps of at most MaxSimulationTimeStep,
// each a chord at the mean of its speeds, the horizontal speed pushed by the air control (clamped to the run
// acceleration, boosted below its threshold) while the input is held forward and slowed by ApplyVelocityBraking's
// substeps when let go.
//   Jumps: a proven jump's band is the widest over the launch speeds, at least twice the takeoff tolerance, and every
//   drawn body of the box taking off anywhere in its takeoff span comes down wholly on the far top; a crate is not
//   climbed by the engine's own capsule with its margins (the reason given), and is with none; a jump from corner to
//   corner needs the capsule with its margins clear of both of the far top's near edges, not a radius along the diagonal.
//   Falling: a Third Person template character (falling braking 1500, air control 0.35) is proven over 1.5 m with its
//   input held forward, not let go, and flies as proven; with no air control the held input does not save a braking
//   body; with no input the least distance holds through braking and friction, and with it held forward the least
//   and the most.
//   Bridges: a level plank rests flat with the overlap its length leaves; one too short is refused, a post well below
//   the plank's line is not under it and one at its height is.

#include "Puzzle/McpPuzzleAir.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "GameFramework/CharacterMovementComponent.h"
#include "Math/RandomStream.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPuzzleJumpsTest, "EngineWire.Physics.Puzzle.Jumps", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPuzzleFallingTest, "EngineWire.Physics.Puzzle.Falling", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPuzzleBridgesTest, "EngineWire.Physics.Puzzle.Bridges", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpPuzzle
{
namespace
{
FPlatform PuzzleBox(const TCHAR* Name, double X0, double X1, double Top, double Y1 = 400.0)
{
    FPlatform P;
    P.Name = Name, P.Min = FVector2D(X0, 0.0), P.Max = FVector2D(X1, Y1), P.Top = Top;
    return P;
}

/** One body of the box, drawn for a trial: what CharacterMovement reads in the air. */
struct FTrialBody
{
    double Jump = 0.0, Gravity = 0.0, Cap = 0.0, Accel = 0.0, Control = 0.0, Brake = 0.0, Friction = 0.0, BoostBelow = 0.0, StepSeconds = 0.05;
};

/** The horizontal speed after one step Dt of PhysFalling (CalcVelocity): pushed by the air control up to the run speed
 *  while the input is held forward, else slowed by ApplyVelocityBraking's substeps (also held, with no air control:
 *  GetAirControl then gives no push, and CalcVelocity brakes a body with none). */
double PuzzleAirSpeed(const FTrialBody& Body, double Vx, bool bHold, double Dt)
{
    if (bHold && Body.Control > 0.0)
    {
        // GetAirControl boosts it (AirControlBoostMultiplier, 2) below the threshold; the push is clamped to the run
        // acceleration
        const double Control = Vx < Body.BoostBelow ? FMath::Min(1.0, 2.0 * Body.Control) : Body.Control;
        return FMath::Min(Vx + FMath::Min(Control, 1.0) * Body.Accel * Dt, FMath::Max(Vx, Body.Cap));
    }
    if (Body.Friction == 0.0 && Body.Brake == 0.0)
    {
        return Vx;
    }
    for (double Left = Dt; Left >= 1e-6;)
    {
        const double H = Left > 0.05 && Body.Friction != 0.0 ? FMath::Min(0.05, Left * 0.5) : Left;
        Left -= H;
        Vx += (-Body.Friction * Vx - Body.Brake) * H;
        if (Vx <= 0.0)
        {
            return 0.0;
        }
    }
    return Vx * Vx <= 1e-4 || (Body.Brake != 0.0 && Vx <= 10.0) ? 0.0 : Vx;
}

/** A flight of Body as PhysFalling steps it, frame by frame (each frame Random draws between 1/240 and 1/10 s, split
 *  into steps of at most StepSeconds, 8 at most), each step's chord at the mean of its speeds: from U cm before B's near
 *  edge (A's edge Dist before it) and Lift above A's top, at V. B's top is Rise above A's and Depth deep, the capsule R
 *  wide each side. Empty when it comes down wholly on B, touching neither A nor B's near side on the way; else what
 *  went wrong. */
FString PuzzleFly(const FTrialBody& Body, FRandomStream& Random, double U, double Lift, double V, bool bHold, double Dist, double Rise, double Depth, double R)
{
    double X = -U, Z = Lift, Vx = V, Vz = Body.Jump;
    for (double T = 0.0; T < 20.0;)
    {
        double Left = FMath::Lerp(1.0 / 240.0, 0.1, double(Random.FRand()));
        for (int32 Step = 1; Left >= 1e-6 && Step <= 8; ++Step)
        {
            const double Dt = Left > Body.StepSeconds && Step < 8 ? FMath::Min(Body.StepSeconds, 0.5 * Left) : Left;
            const double Vx0 = Vx, Vz0 = Vz;
            Vx = PuzzleAirSpeed(Body, Vx, bHold, Dt), Vz -= Body.Gravity * Dt;
            const double X1 = X + 0.5 * (Vx0 + Vx) * Dt, Z1 = Z + 0.5 * (Vz0 + Vz) * Dt;
            Left -= Dt, T += Dt;
            if (Z1 < 0.0 && X1 - R < -Dist)
            {
                return FString::Printf(TEXT("came down on A at %.2f s"), T);
            }
            if (X + R <= 0.0 && X1 + R > 0.0 && Z + (-R - X) / (X1 - X) * (Z1 - Z) < Rise)
            {
                return FString::Printf(TEXT("met B's near side %.2f cm below its top"), Rise - (Z + (-R - X) / (X1 - X) * (Z1 - Z)));
            }
            if (Z1 <= Rise && Z > Rise)
            {
                const double Down = X + (Z - Rise) / (Z - Z1) * (X1 - X);
                if (Down + R > 0.0)
                {
                    return Down >= R && Down <= Depth - R ? FString() : FString::Printf(TEXT("came down %.2f cm past B's near edge, outside [%.2f, %.2f]"), Down, R, Depth - R);
                }
            }
            X = X1, Z = Z1;
        }
    }
    return TEXT("never came down on B");
}

/** Every drawn body of the box (its corners first), launched at J's speed from anywhere in its proven takeoff span, up
 *  to FloorGapCm above the floor, with the input J was proven with (either, when proven hands-free), comes down wholly
 *  on B; and the run-up fits behind the takeoff. */
bool PuzzleCarriesAll(FAutomationTestBase& Test, const FBody& Body, const FJump& J, double Dist, double Rise, double Room, double Depth, double Near)
{
    if (J.Reach != EReach::All || J.Takeoff.Hi + J.RunCm > Near + Room + 1e-6 || J.Band.Hi - J.Band.Lo < J.Takeoff.Hi - J.Takeoff.Lo)
    {
        Test.AddError(TEXT("the jump is not proven, its run-up does not fit, or its takeoff span is wider than its band"));
        return false;
    }
    FRandomStream Random(7);
    for (int32 K = 0; K < 3000; ++K)
    {
        auto Pick = [K, &Random](const FInterval& Box, int32 Bit) { return FMath::Lerp(Box.Lo, Box.Hi, K < 16 ? double((K >> Bit) & 1) : double(Random.FRand())); };
        FTrialBody Trial;
        Trial.Jump = Pick(Body.Jump, 0), Trial.Gravity = Pick(Body.Gravity, 1), Trial.Cap = Pick(Body.Speed, 2), Trial.Accel = Pick(Body.Accel, 3);
        Trial.Control = Body.AirControl, Trial.Brake = Body.AirBrake, Trial.Friction = Body.AirFriction, Trial.BoostBelow = Body.BoostBelow, Trial.StepSeconds = Body.StepSeconds;
        const double Back = FMath::Lerp(J.Takeoff.Lo, J.Takeoff.Hi, double(Random.FRand()));
        const bool bHold = !J.bHandsFree || Random.FRand() < 0.5f;
        const FString Why = PuzzleFly(Trial, Random, Dist + Back, FloorGapCm * Random.FRand(), J.LaunchSpeed, bHold, Dist, Rise, Depth, Body.Radius + Body.MarginCm);
        if (!Why.IsEmpty())
        {
            Test.AddError(FString::Printf(TEXT("jump %.1f, gravity %.1f, run %.1f, %s, taking off %.2f cm back: %s"), Trial.Jump, Trial.Gravity, Trial.Cap,
                                          bHold ? TEXT("held forward") : TEXT("let go"), Back, *Why));
            return false;
        }
    }
    return true;
}

/** J proven, its band at least twice the tolerance, and carried as proven. */
void PuzzleProven(FAutomationTestBase& Test, const TCHAR* What, const FBody& Body, double Dist, double Rise, double Room, double Depth, double Near, double Tol)
{
    const FJump J = JumpOf(Body, Dist, Rise, Room, Depth, Near, Tol);
    if (Test.TestTrue(FString::Printf(TEXT("%s is proven (%s)"), What, *J.Why), J.Reach == EReach::All))
    {
        Test.TestTrue(FString::Printf(TEXT("%s: its band is at least twice the tolerance"), What), J.Band.Hi - J.Band.Lo >= 2.0 * Tol);
        Test.TestTrue(FString::Printf(TEXT("%s: its launch speed is one every body has"), What), J.LaunchSpeed <= Body.Speed.Lo);
        PuzzleCarriesAll(Test, Body, J, Dist, Rise, Room, Depth, Near);
    }
}
} // namespace
} // namespace McpPuzzle

bool FMcpPuzzleJumpsTest::RunTest(const FString& Parameters)
{
    using namespace McpPuzzle;
    FBody Box;
    Box.Jump = FInterval(400.0, 440.0), Box.Gravity = FInterval(950.0, 1000.0), Box.Speed = FInterval(580.0, 620.0);
    PuzzleProven(*this, TEXT("a 2 m level gap"), Box, 200.0, 0.0, 600.0, 400.0, 0.0, 5.0);
    PuzzleProven(*this, TEXT("a 1.2 m gap up 60 cm"), Box, 120.0, 60.0, 600.0, 400.0, 0.0, 5.0);
    PuzzleProven(*this, TEXT("a 2 m drop off an edge"), Box, 0.0, -200.0, 600.0, 400.0, 0.0, 5.0);
    const FJump Far = JumpOf(Box, 600.0, 0.0, 600.0, 400.0, 0.0, 5.0);
    TestTrue(TEXT("a 6 m gap is not, and says by how much it falls short"), Far.Reach == EReach::None && Far.Why.Contains(TEXT("short")));
    TestTrue(TEXT("a rise only the strongest jump clears is partial"), JumpOf(Box, 60.0, 0.5 * 430.0 * 430.0 / 1000.0 - 1.0, 600.0, 400.0, 0.0, 5.0).Reach == EReach::Some);
    TestTrue(TEXT("a rise no jump clears is not"), JumpOf(Box, 60.0, 110.0, 600.0, 400.0, 0.0, 5.0).Reach == EReach::None);

    // the engine's Character, 1.5 m level: the band is the widest over the launch speeds, not the one at the slowest
    const FBody Stock;
    PuzzleProven(*this, TEXT("the engine Character over 1.5 m"), Stock, 150.0, 0.0, 400.0, 400.0, 0.0, 5.0);
    const FJump Wide = JumpOf(Stock, 150.0, 0.0, 400.0, 400.0, 0.0, 5.0);
    TestTrue(TEXT("its band is far wider than its tolerance"), Wide.Band.Hi - Wide.Band.Lo > 250.0);
    TestTrue(TEXT("a takeoff tolerance of 100 cm is proven there"), JumpOf(Stock, 150.0, 0.0, 400.0, 400.0, 0.0, 100.0).Reach == EReach::All);
    TestTrue(TEXT("one wider than half its band is not"), JumpOf(Stock, 150.0, 0.0, 400.0, 400.0, 0.0, 160.0).Reach != EReach::All);
    PuzzleProven(*this, TEXT("a crate step jump 1.5 m down to the level"), Stock, 150.0, -80.0, 80.0, 400.0, CrateEdgeGapCm, 5.0);

    // onto an 80 cm crate: the capsule with its margins (88 cm) is wider than the crate's top, so it is never climbed
    const FJump Climb = JumpOf(Stock, 0.0, 80.0, 160.0, 80.0, Stock.Radius, 5.0);
    TestTrue(TEXT("the engine Character does not climb an 80 cm crate, and says why"), Climb.Reach == EReach::None && Climb.Why.Contains(TEXT("narrower than the capsule")));
    FBody Bare = Stock;
    Bare.MarginCm = 0.0;
    PuzzleProven(*this, TEXT("with no margin, the climb onto the crate"), Bare, 0.0, 80.0, 160.0, 80.0, Bare.Radius, 3.0);

    // corner to corner, a metre each way: the capsule comes down at least its radius with its margin past both near edges
    FSpec Corner;
    Corner.Platforms = {PuzzleBox(TEXT("A"), 0.0, 400.0, 0.0), PuzzleBox(TEXT("B"), 500.0, 900.0, 0.0, 900.0)};
    Corner.Platforms[1].Min.Y = 500.0;
    const FMoves CornerMoves = MovesOf(Corner);
    const FJump& Diagonal = CornerMoves.Jump[1];
    const FVector2D Along = CornerMoves.G(0, 1).Dir;
    const double Clear = Diagonal.Land.Lo * FMath::Min(FMath::Abs(Along.X), FMath::Abs(Along.Y)), Inset = Stock.Radius + Stock.MarginCm;
    TestTrue(FString::Printf(TEXT("a corner jump is proven, coming down %.1f cm clear of both near edges (%s)"), Clear, *Diagonal.Why), Diagonal.Reach == EReach::All && Clear >= Inset - 1e-6);
    TestTrue(TEXT("and it needs that inset along the diagonal"), Diagonal.Need >= CornerMoves.G(0, 1).Dist + Inset * FMath::Sqrt(2.0) - 1e-6);

    // what a jump flies over: a level platform between two others (room for a crate on it), and a pit
    FSpec Row3;
    Row3.Platforms = {PuzzleBox(TEXT("A"), 0.0, 400.0, 0.0), PuzzleBox(TEXT("B"), 400.0, 800.0, 0.0), PuzzleBox(TEXT("C"), 800.0, 1200.0, 0.0)};
    const FMoves Row3Moves = MovesOf(Row3);
    TestTrue(TEXT("A to C over B is not proven: a crate on B is in the way"), Row3Moves.Jump[2].Reach == EReach::None && Row3Moves.Jump[2].Over == 1);
    Row3.Platforms[1].Top = -300.0;
    const FMoves PitMoves = MovesOf(Row3);
    TestTrue(TEXT("A to C over a pit is proven"), PitMoves.Jump[2].Reach == EReach::All && PitMoves.Jump[2].Over < 0);
    TestTrue(TEXT("and passes through a gate's wall between the pit and C"), Crosses(Row3, PitMoves, 0, 2, false, 1, 2));
    TestFalse(TEXT("but not through the walls of its own pair"), Crosses(Row3, PitMoves, 0, 2, false, 2, 0));
    TestTrue(TEXT("a walking capsule floats at most MAX_FLOOR_DIST over its floor"), FMath::Abs(FloorGapCm - double(UCharacterMovementComponent::MAX_FLOOR_DIST)) < 1e-4);
    return true;
}

bool FMcpPuzzleFallingTest::RunTest(const FString& Parameters)
{
    using namespace McpPuzzle;
    // the Third Person template's character: it brakes hard in the air with no input, so it is proven with the input
    // held forward only
    FBody Third;
    Third.Jump = FInterval(700.0), Third.Speed = FInterval(500.0), Third.Radius = 42.0, Third.AirControl = 0.35, Third.AirBrake = 1500.0;
    PuzzleProven(*this, TEXT("the Third Person character over 1.5 m"), Third, 150.0, 0.0, 400.0, 400.0, 0.0, 5.0);
    TestFalse(TEXT("with its input held forward, not let go"), JumpOf(Third, 150.0, 0.0, 400.0, 400.0, 0.0, 5.0).bHandsFree);
    FBody Rough;
    Rough.AirFriction = 3.0, Rough.AirBrake = 200.0;
    PuzzleProven(*this, TEXT("a body with falling friction 3 and braking 200 over 1 m"), Rough, 100.0, 0.0, 400.0, 400.0, 0.0, 5.0);
    // with no air control the input held forward pushes nothing: the braking stops it short, held or not
    FBody Stiff;
    Stiff.AirControl = 0.0, Stiff.AirBrake = 1500.0;
    const FJump StiffJump = JumpOf(Stiff, 150.0, 0.0, 400.0, 400.0, 0.0, 5.0);
    TestTrue(TEXT("no air control and braking 1500: 1.5 m not proven"), StiffJump.Reach != EReach::All && StiffJump.Why.Contains(TEXT("short")));
    Stiff.AirBrake = 0.0;
    TestTrue(TEXT("no air control and no braking: 1.5 m proven with no input"), JumpOf(Stiff, 150.0, 0.0, 400.0, 400.0, 0.0, 5.0).bHandsFree);

    // the bounds themselves: with no input every drawn flight is at least the least, held forward at most the most
    FRandomStream Random(11);
    for (int32 K = 0; K < 400; ++K)
    {
        FBody Body;
        Body.Accel = FInterval(FMath::Lerp(500.0, 4000.0, double(Random.FRand())));
        Body.AirControl = K % 10 == 0 ? 0.0 : FMath::Lerp(0.0, 1.5, double(Random.FRand())), Body.AirBrake = FMath::Lerp(0.0, 3000.0, double(Random.FRand()));
        Body.AirFriction = FMath::Lerp(0.0, 8.0, double(Random.FRand()));
        const double V = FMath::Lerp(30.0, 600.0, double(Random.FRand()));
        FTrialBody Trial;
        Trial.Cap = Body.Speed.Lo, Trial.Accel = Body.Accel.Lo, Trial.Control = Body.AirControl, Trial.Brake = Body.AirBrake, Trial.Friction = Body.AirFriction, Trial.BoostBelow = Body.BoostBelow;
        for (const bool bHold : {false, true})
        {
            const FAir Air = AirOf(Body, V, !bHold);
            double X = 0.0, Vx = V, T = 0.0;
            while (T < 1.5)
            {
                double Left = FMath::Lerp(1.0 / 240.0, 0.1, double(Random.FRand()));
                for (int32 Step = 1; Left >= 1e-6 && Step <= 8; ++Step)
                {
                    const double Dt = Left > 0.05 && Step < 8 ? FMath::Min(0.05, 0.5 * Left) : Left;
                    const double Vx0 = Vx;
                    Vx = PuzzleAirSpeed(Trial, Vx, bHold, Dt);
                    X += 0.5 * (Vx0 + Vx) * Dt, Left -= Dt, T += Dt;
                }
                const bool bWithin = X >= AirLeast(Air, T) - 1e-6 && (!bHold || X <= AirMost(Air, T) + 1e-6);
                if (!bWithin)
                {
                    AddError(FString::Printf(TEXT("V %.1f, control %.2f, braking %.0f, friction %.2f, %s: %.3f cm at %.3f s, outside its bound %.3f"), V, Body.AirControl, Body.AirBrake,
                                             Body.AirFriction, bHold ? TEXT("held") : TEXT("let go"), X, T, bHold ? AirMost(Air, T) : AirLeast(Air, T)));
                    return true;
                }
            }
        }
    }
    return true;
}

bool FMcpPuzzleBridgesTest::RunTest(const FString& Parameters)
{
    using namespace McpPuzzle;
    FSpec Span;
    Span.Platforms = {PuzzleBox(TEXT("A"), 0.0, 400.0, 0.0), PuzzleBox(TEXT("B"), 600.0, 1000.0, 0.0)};
    const FBridgeFit Level = BridgeOf(Span, 0, 1, 300.0);
    TestTrue(TEXT("a 3 m plank fits a 2 m level gap"), Level.bFits);
    TestTrue(TEXT("it rests flat"), Level.PitchDeg.Lo <= 0.0 && Level.PitchDeg.Hi >= 0.0 && Level.PitchDeg.Hi - Level.PitchDeg.Lo < 1e-6);
    TestTrue(TEXT("with the overlap its length leaves"), Level.Overlap.Lo >= 300.0 - 200.0 - 4.0 - 1e-9 && Level.Overlap.Hi <= 300.0 - 200.0 + 4.0 + 1e-9);
    TestFalse(TEXT("a 2.1 m plank does not"), BridgeOf(Span, 0, 1, 210.0).bFits);
    Span.Platforms.Add(PuzzleBox(TEXT("Post"), 450.0, 550.0, -300.0, 250.0));
    TestTrue(TEXT("a post 3 m below the plank's line is not under it"), BridgeOf(Span, 0, 1, 300.0).bFits);
    Span.Platforms.Last().Top = 0.0;
    const FBridgeFit Post = BridgeOf(Span, 0, 1, 300.0);
    TestTrue(TEXT("one level with the tops is, and is named"), !Post.bFits && Post.Why.Contains(TEXT("Post")));
    Span.Platforms.Pop();
    Span.Platforms[1].Top = 60.0;
    const FBridgeFit Rising = BridgeOf(Span, 0, 1, 300.0);
    TestTrue(TEXT("one up 60 cm rests nose up"), Rising.bFits && Rising.PitchDeg.Lo > 16.0 && Rising.PitchDeg.Hi < 17.2);
    return true;
}
#endif
