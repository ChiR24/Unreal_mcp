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
// character in a box of jump speed, gravity and run speed (outward-rounded interval arithmetic over the ballistic arc,
// McpPuzzleReach.cpp), and a dropped bridge comes to rest on the far platform at a walkable slope with a proven overlap
// for every plank length and hinge place in their tolerance. Those moves are facts of an answer set program
// (McpPuzzleProgram.cpp, solved by clingo, E2) that plans the shortest solution, or proves there is none within the
// horizon and names the elements that conflict; a plan is replayed step by step against the same facts before it is
// trusted. The generator places elements on the platforms so that every puzzle it makes is solvable and needs each of
// them.
namespace McpPuzzle
{
using McpValidated::FInterval;

constexpr const TCHAR* Tag = TEXT("EngineWire physics puzzle");
constexpr const TCHAR* CrateTag = TEXT("EngineWirePuzzleCrate");

/** The body that solves the puzzle: each of Jump (cm/s, up), Gravity (cm/s^2, down), Speed (cm/s) and Accel (its run's
 *  acceleration, cm/s^2) a range. */
struct FBody
{
    FInterval Jump = FInterval(420.0), Gravity = FInterval(980.0), Speed = FInterval(600.0), Accel = FInterval(2048.0);
    double Radius = 34.0, HalfHeight = 88.0, StepCm = 45.0, WalkableDeg = 44.765;
    double MarginCm = 10.0; // kept clear beyond the capsule at every edge a jump clears or lands by
    FString ClassPath; // the character class read, when one was given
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
    double Need = 0.0;                // edge to edge plus a radius: what landing the whole capsule on the far top takes
    double LaunchSpeed = 0.0;         // one run speed every body in the box can leave with (cm/s)
    double BackCm = 0.0;              // the takeoff point behind A's edge that works for every body at that speed
    FInterval Band = FInterval(0.0);  // every such takeoff point, cm behind the edge
    int32 Over = -1;                  // a platform the arc does not clear, which leaves the jump unproven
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
/** The jump over Dist (edge to edge) to a top Rise above and Depth deep, with Room of A behind the edge: proven when one
 *  run speed and one takeoff point make every body in the box clear the far edge rising and land its whole capsule on
 *  the far top, neither short nor past it, after a run-up that fits behind the takeoff point. */
FJump JumpOf(const FBody& Body, double Dist, double Rise, double Room, double Depth);

FBridgeFit BridgeOf(const FSpec& Spec, int32 A, int32 B, double Length);

// --- what a jump flies over (McpPuzzleCorridor.cpp)
/** A gate's wall between A and B in plan: its centre, the direction across it (A to B) and its thickness by width. */
void GateWall(const FSpec& Spec, const FMoves& M, int32 A, int32 B, FVector2D& Centre, FVector2D& Dir, FVector2D& Size);
/** A platform other than A and B that the proven jump's lowest arc does not clear (a crate's height on it when it has
 *  room for one), Floor the top it leaves from; -1 when it clears every one. */
int32 Obstacle(const FSpec& Spec, const FMoves& M, int32 A, int32 B, const FGap& G, const FJump& J, double Floor);
/** A platform other than A and B under a bridge plank hinged at A's edge and reaching Reach cm across the gap (it would
 *  come down on it); -1 when none is. */
int32 UnderPlank(const FSpec& Spec, int32 A, int32 B, const FGap& G, double Reach);
/** A gate's wall between GA and GB stands in the plane a bridge plank from A to B falls through. */
bool PlankMeetsWall(const FSpec& Spec, const FMoves& M, int32 A, int32 B, double Reach, int32 GA, int32 GB);
/** The proven jump (or crate step jump) from A to B passes through the wall of a gate between GA and GB. */
bool Crosses(const FSpec& Spec, const FMoves& M, int32 A, int32 B, bool bStep, int32 GA, int32 GB);
FMoves MovesOf(const FSpec& Spec);

/** A crate's spot on its platform: slot 0 is the free spot, slot k the k-th plate's. */
FVector SlotPoint(const FSpec& Spec, int32 Platform, int32 Slot);
int32 SlotOf(const FSpec& Spec, int32 Plate);

// --- planning
struct FAction
{
    enum EKind : uint8 { Walk, Jump, Step, Bridge, Shove } Kind = Walk;
    int32 From = 0, To = 0;       // platforms (for Shove, the crate's location before and after: platform or plate)
    int32 Crate = -1, Via = -1;   // the crate shoved or stepped from; the bridge crossed
    bool bToPlate = false, bFromPlate = false;
};

struct FPlan
{
    enum EVerdict : uint8 { Solvable, Unsolvable, Timeout, Error } Verdict = Error;
    TArray<FAction> Steps;
    bool bReplayed = false;        // the independent replay agreed with every step
    FString ReplayWhy;
    TArray<FString> Conflict;      // on Unsolvable: the elements (gate:<name>, goal) that cannot all hold
    TArray<int32> Reachable;       // on Unsolvable: the platforms the body can reach with every gate removed
    bool bOptimal = false;
    double Seconds = 0.0;
    FString Fault; // the solver's message, on Error
};

FString Program(const FSpec& Spec, const FMoves& M);
FPlan Solve(const FSpec& Spec, const FMoves& M);
/** The platforms the body reaches from the start with every gate open (a plan's Reachable on Unsolvable). */
TArray<int32> ReachableFromStart(const FSpec& Spec, const FMoves& M);
bool Replay(const FSpec& Spec, const FMoves& M, const TArray<FAction>& Steps, FString& Why);

/** Generation: counts of each element; the placements come from clingo under the rules (all on by default). */
struct FAsk
{
    int32 Crates = 1, Plates = 1, Gates = 1, Bridges = 0, Seed = 1;
};
struct FGenerated
{
    bool bOk = false;
    TArray<FString> Conflict; // the rules that cannot all hold, when nothing fits
    FString Error;
    int32 Rounds = 0;         // placements tried until one's shortest plan needed every element
};
const TArray<FString>& GenerateRules();
FString GenerateProgram(const FSpec& Spec, const FMoves& M, const FAsk& Ask);
FGenerated Generate(FSpec& Spec, const FMoves& M, const FAsk& Ask);

// --- the call
bool ReadSpec(UWorld& World, const TSharedPtr<FJsonObject>& Payload, FSpec& Out, FAsk& Ask, bool& bGenerate, FString& Why, FString& Code);
TSharedPtr<FJsonObject> Report(const FSpec& Spec, const FMoves& M, const FPlan& Plan);
FString Describe(const FSpec& Spec, const FAction& A);

bool HandleAuditPuzzle(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleCompilePuzzle(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpPuzzle
