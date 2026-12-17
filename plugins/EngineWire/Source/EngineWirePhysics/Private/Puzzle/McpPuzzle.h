// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Foundation/Solvers/Validated/McpInterval.h"

class FMcpBridgeWebSocket;
class UEngineWireSubsystem;
class UWorld;

// animation_physics audit_physics_puzzle and compile_physics_puzzle: a traversal puzzle on a level's platforms (actors
// whose tops are walked on) with pushable crates, pressure plates, gates a plate opens and hinged bridges a plate
// drops. Which moves the body can make is proven, not sampled: a jump between two platforms reaches for every
// character in a box of jump speed, gravity and run speed, its flight as CharacterMovement integrates it (the air
// control a held input gives, the falling braking with none; McpPuzzleAir.cpp) in outward-rounded interval arithmetic
// (McpPuzzleReach.cpp), and a dropped bridge comes to rest on the far platform at a walkable slope with a proven overlap
// for every plank length and hinge place in their tolerance. Those moves are facts of an answer set program
// (McpPuzzleProgram.cpp, solved by clingo, E2) that plans the shortest solution, or proves there is none within the
// horizon and names the elements that conflict; a plan is replayed step by step against the same facts before it is
// trusted. The generator places elements on the platforms so that every puzzle it keeps has a proven-shortest plan that
// uses each of them (McpPuzzlePlan.h).
namespace McpPuzzle
{
using McpValidated::FInterval;

constexpr const TCHAR* Tag = TEXT("EngineWire physics puzzle");
constexpr const TCHAR* CrateTag = TEXT("EngineWirePuzzleCrate");
/** How far behind a platform's edge a crate stepped from is set (its front face): the step jump's takeoff ground. */
constexpr double CrateEdgeGapCm = 1.0;
constexpr double PlateCm = 10.0;
/** The most a walking capsule floats above its floor (UCharacterMovementComponent::MAX_FLOOR_DIST): a jump may leave
 *  from that much above the top it runs on. */
constexpr double FloorGapCm = 2.4;
/** How far from level a bridge's plank leans, standing at its hinge until its plate drops it. */
constexpr double PlankUprightDeg = 85.0;

/** The body that solves the puzzle: each of Jump (cm/s, up), Gravity (cm/s^2, down), Speed (its run speed, which is
 *  also the most it flies at, cm/s) and Accel (its run acceleration, cm/s^2) a range. */
struct FBody
{
    FInterval Jump = FInterval(420.0), Gravity = FInterval(980.0), Speed = FInterval(600.0), Accel = FInterval(2048.0);
    double Radius = 34.0, HalfHeight = 88.0, StepCm = 45.0, WalkableDeg = 44.765;
    double MarginCm = 10.0; // kept clear beyond the capsule at every edge a jump clears or lands by
    // In the air (UCharacterMovementComponent::PhysFalling): an input held forward adds AirControl times the run
    // acceleration up to the run speed; with no input the speed falls by AirBrake (BrakingDecelerationFalling) and
    // AirFriction times itself (FallingLateralFriction, or BrakingFriction with bUseSeparateBrakingFriction, times
    // BrakingFrictionFactor).
    double AirControl = 0.05, AirBrake = 0.0, AirFriction = 0.0;
    double BoostBelow = 25.0;  // AirControlBoostVelocityThreshold (0 when no boost): launches are at least this fast
    double StepSeconds = 0.05; // MaxSimulationTimeStep: the longest step the movement integrates the flight in
    double Terminal = 4000.0;  // the terminal fall speed (cm/s)
    FString ClassPath;         // the character class read, when one was given
};

struct FPlatform
{
    FString Name; // its actor's label
    FVector2D Min = FVector2D::ZeroVector, Max = FVector2D::ZeroVector;
    double Top = 0.0;
};

struct FCrate { FString Name; int32 Platform = 0; };
struct FPlate { FString Name; int32 Platform = 0; };
struct FGate { FString Name; int32 A = 0, B = 0; TArray<int32> Plates; };
struct FBridge { FString Name; int32 A = 0, B = 0; int32 Plate = 0; double Length = 0.0; };

/** Where A faces B: the nearest points of their footprints and the unit direction between them (A's edge to B's). */
struct FGap
{
    double Dist = 0.0;
    FVector2D From = FVector2D::ZeroVector, To = FVector2D::ZeroVector, Dir = FVector2D(1.0, 0.0);
    double Facing = 0.0; // the length of the edges' shared span (0 at a corner)
};

enum class EReach : uint8
{
    All,  // proven for every body in the box
    Some, // for some bodies only: not used by the planner
    None  // for none
};

struct FJump
{
    EReach Reach = EReach::None;
    bool bHandsFree = false;              // proven with no input as well as with the input held forward
    double Need = 0.0;                    // edge to edge plus the landing's inset: what landing the whole capsule on the far top takes
    double LaunchSpeed = 0.0;             // one run speed every body in the box can leave with (cm/s)
    double BackCm = 0.0;                  // the proven takeoff point behind A's edge: the tolerance past Band's near end
    FInterval Band = FInterval(0.0);      // every takeoff point that works for every body at that speed, cm behind the edge
    FInterval Takeoff = FInterval(0.0);   // the proven takeoff: BackCm give or take the tolerance
    FInterval Land = FInterval(0.0);      // where the capsule's centre comes down, cm past B's near edge, from Takeoff
    double RunCm = 0.0;                   // the run-up behind the takeoff point
    double FlightSeconds = 0.0;           // the latest landing after takeoff
    int32 Over = -1;                      // a platform the arc does not clear, which leaves the jump unproven
    FString Why;                          // why it is not proven
};

struct FBridgeFit
{
    bool bFits = false;
    FInterval PitchDeg = FInterval(0.0); // the plank's rest angle, nose up toward B
    FInterval Overlap = FInterval(0.0);  // how far the plank reaches past B's edge
    FString Why;
    FVector Hinge = FVector::ZeroVector;
    double YawDeg = 0.0, Length = 0.0;
};

struct FSpec
{
    FBody Body;
    TArray<FPlatform> Platforms;
    TArray<FCrate> Crates;
    TArray<FPlate> Plates;
    TArray<FGate> Gates;
    TArray<FBridge> Bridges;
    int32 Start = 0, Goal = 0;
    int32 Horizon = 20;
    double CrateCm = 80.0, PlankWidthCm = 150.0, PlankCm = 10.0, ToleranceCm = 2.0, MinOverlapCm = 30.0;
    double TakeoffCm = 5.0; // how far a jump's takeoff may be off its proven point (at least 1)
    double BudgetSeconds = 20.0;
};

/** The moves of the body between platforms: every pair's jump, walk, crate step and crate push. */
struct FMoves
{
    int32 N = 0;
    TArray<FGap> Gap;      // N*N
    TArray<FJump> Jump;    // N*N
    TArray<FJump> Step;    // N*N: the jump from a crate's top at A's edge
    TArray<bool> Walk;     // N*N
    TArray<bool> Push;     // N*N: a crate shoved from A comes to rest on B
    TArray<FJump> Climb;   // per platform: onto a crate standing on it
    TArray<int32> Slots;   // per platform: the crate spots it has room for (one free, the rest plates)
    const FGap& G(int32 A, int32 B) const { return Gap[A * N + B]; }
};

FGap GapOf(const FPlatform& A, const FPlatform& B);
/** How deep P is along Dir (its side along an axis, its shorter side for a diagonal). */
double DepthAlong(const FPlatform& P, const FVector2D& Dir);
/** The jump over Dist (edge to edge) to a top Rise above and DepthB deep, taking off from ground Near to Near + Room
 *  behind A's edge: proven when one run speed and one takeoff point, give or take Tol, make every body in the box clear
 *  the far edge rising and land its whole capsule on the far top, neither short nor past it, after a run-up that fits
 *  behind the takeoff point. Inset is how far past B's near edge the capsule's centre must come down, in capsule radii
 *  with the margin: 1 across an edge; across a corner, along the diagonal, 1 over the diagonal's lesser component, so
 *  the capsule clears both of B's near edges. */
FJump JumpOf(const FBody& Body, double Dist, double Rise, double Room, double DepthB, double Near, double Tol, double Inset = 1.0);

FBridgeFit BridgeOf(const FSpec& Spec, int32 A, int32 B, double Length);

// --- what a jump flies over and lands among (McpPuzzleCorridor.cpp)
/** A rectangle in plan, for what a jump, a plank or a gate's wall sweeps or stands on: a centre, the unit direction of
 *  its length, and its half length and half width. Two meet by the separating axis test. */
struct FStrip
{
    FVector2D Centre = FVector2D::ZeroVector, Dir = FVector2D(1.0, 0.0);
    double HalfLen = 0.0, HalfWide = 0.0;
};

bool StripsMeet(const FStrip& P, const FStrip& Q);
FStrip Footprint(const FPlatform& P);
/** A square of Side centred at Where (a crate, a plate's pad). */
FStrip SquareAt(const FVector& Where, double Side);
/** The strip along G's line, S0 to S1 cm past A's edge, HalfWide either side of it. */
FStrip AlongGap(const FGap& G, double S0, double S1, double HalfWide);
/** How far along G (from A's edge) P's footprint begins and ends. */
void ExtentAlong(const FPlatform& P, const FGap& G, double& Lo, double& Hi);
/** The wall of a gate between GA and GB (GateWall). */
FStrip WallOf(const FSpec& Spec, int32 GA, int32 GB);
/** The lowest the feet of the proven jump J may be, above the ground it left, while the capsule's centre may be over
 *  S0 to S1 cm past A's edge: the earliest the fastest body reaches it to the latest the slowest leaves it, the takeoff
 *  anywhere in its window (the arc is concave, so the least is at an end of that while). */
double ArcLowestOver(const FSpec& Spec, const FJump& J, double S0, double S1);
/** Everything the proven jump (or crate step jump) from A to B sweeps in plan: its run-up, takeoff, flight and landing. */
FStrip SweptBy(const FSpec& Spec, const FMoves& M, int32 A, int32 B, bool bStep);
/** A gate's wall between A and B in plan: its centre, the direction across it (A to B) and its thickness by width. It
 *  fills their gap and spans both platforms' whole extent across it and a capsule with its margin beyond each end, so
 *  no hop gets around its end. */
void GateWall(const FSpec& Spec, int32 A, int32 B, FVector2D& Centre, FVector2D& Dir, FVector2D& Size);
/** The heights every gate's wall stands over while shut: from below the lowest platform top to above the highest any
 *  body jumps from the highest top with a crate on it. A body's feet are never below the lowest top (an arc lies above
 *  its ends), so a shut wall stops whatever crosses its footprint in plan, and an open one, sunk below that span, stops
 *  nothing. */
void GateSpan(const FSpec& Spec, double& Bottom, double& Top);
/** A platform other than A and B that comes within a capsule with its margin of the wall a gate between them stands as;
 *  -1 when none does. Such a gate is refused: its wall would stand in that platform's moves, and only its own pair's
 *  passage and the jumps across its footprint are known to shut with it. */
int32 WallMeets(const FSpec& Spec, int32 A, int32 B);
/** A platform other than A and B that the proven jump's lowest arc does not clear (a crate's height on it when it has
 *  room for one), Floor the top it leaves from; -1 when it clears every one. */
int32 Obstacle(const FSpec& Spec, const FMoves& M, int32 A, int32 B, const FGap& G, const FJump& J, double Floor);
/** A platform other than A and B a bridge plank hinged at A's edge comes down on, Reach cm across the gap at a rest
 *  pitch of PitchDeg or more; -1 when none is. */
int32 UnderPlank(const FSpec& Spec, int32 A, int32 B, const FGap& G, double Reach, double PitchDeg);
/** A gate's wall between GA and GB stands in the plane a bridge plank from A to B falls through. */
bool PlankMeetsWall(const FSpec& Spec, const FMoves& M, int32 A, int32 B, double Reach, int32 GA, int32 GB);
/** The proven jump (or crate step jump) from A to B passes through the wall of a gate between GA and GB. */
bool Crosses(const FSpec& Spec, const FMoves& M, int32 A, int32 B, bool bStep, int32 GA, int32 GB);
/** A crate standing at Where is in the run-up, takeoff or landing of the proven jump (or step jump) from A to B. */
bool CrateInWay(const FSpec& Spec, const FMoves& M, int32 A, int32 B, bool bStep, const FVector& Where);
/** A plate's pad with the middle of its top at Where lies where that jump takes off or lands, or under the step jump's
 *  crate (a crate stepped from must stand level at the edge). */
bool PadInWay(const FSpec& Spec, const FMoves& M, int32 A, int32 B, bool bStep, const FVector& Where);
/** Crate C at location L (a platform, or -1 - plate) stands on A or B in the way of that jump: the elements' own
 *  terms of CrateInWay, shared by the plan's facts and its replay. */
bool CrateBlocks(const FSpec& Spec, const FMoves& M, int32 A, int32 B, bool bStep, int32 C, int32 L);
/** A plate of Spec has its pad in the way of that jump (PadInWay). */
bool PadBlocks(const FSpec& Spec, const FMoves& M, int32 A, int32 B, bool bStep);
/** The plank (Length long) of a bridge from BA to BB, standing at BA's edge until its plate drops it, is in that jump's
 *  way: on its run-up, in its flight or where it lands. */
bool PlankInWay(const FSpec& Spec, const FMoves& M, int32 A, int32 B, bool bStep, int32 BA, int32 BB, double Length);
FMoves MovesOf(const FSpec& Spec);

/** A plate's pad: its side (it is PlateCm thick). */
inline double PadSide(const FSpec& Spec) { return Spec.CrateCm + 30.0; }
/** A crate's spot on its platform: slot 0 is the free spot, slot k the k-th plate's. */
FVector SlotPoint(const FSpec& Spec, int32 Platform, int32 Slot);
int32 SlotOf(const FSpec& Spec, int32 Plate);
/** Where crate Crate stands at Location (a platform's free spot, or a plate when bPlate): its centre. */
FVector CratePoint(const FSpec& Spec, int32 Crate, int32 Location, bool bPlate);
/** Where a crate stepped from on A toward B stands (its centre), CrateEdgeGapCm behind A's edge. */
FVector StepSpot(const FSpec& Spec, const FMoves& M, int32 A, int32 B);
/** Every place a crate on platform P (off its plates) may stand: its free spot, and P's edge spot of each step jump the
 *  body may make from P (a crate stepped from stays at that edge). */
TArray<FVector> CrateSpots(const FSpec& Spec, const FMoves& M, int32 Crate, int32 P);

// --- the calls (McpPuzzleHandlers.cpp, McpPuzzleCompile.cpp; their planning in McpPuzzlePlan.h)
bool HandleAuditPuzzle(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleCompilePuzzle(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpPuzzle
