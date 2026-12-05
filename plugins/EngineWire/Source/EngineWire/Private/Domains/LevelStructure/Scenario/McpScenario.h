// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

// manage_level_structure generate_scenario (E11 fixtures): a scenario is a small program in the manner of Scenic
// (Fremont et al., PLDI 2019). Objects, each with a count, a mesh or class (or a choice of them) and a range for every
// coordinate, the yaw and the scale, may be dropped onto whatever stands below; requirements bound the distance across
// the ground between objects, and no two may overlap seen from above unless allowed. A variant is solved, not drawn
// and thrown away: the attributes no rule speaks of (which mesh, the yaw, the scale, a z off the ground) are drawn from
// the seed, and then where each object stands and how many there are is an answer set program solved by clingo (as
// generate_dungeon is), randomized by the same seed, over a lattice of points across the region. The region, the
// ground under each point, the counts, the distances and the overlaps are its rules, each guarded by an assumption, so
// a scenario no placement meets is proved so and answered with the rules that conflict, shrunk until each is needed.
// Every placement found is checked again on its real coordinates before it is kept. Variants are spawned side by side
// as test fixtures (a stuck spot, a blocked route, a goal out of reach), and a scenario can be kept as a file under
// Saved/EngineWire/Scenarios to be drawn again.
namespace McpScenario
{
/** Boxes may touch by this much (cm) and not overlap. */
constexpr double Touch = 1.0;

/** A value drawn uniformly in [Min, Max]; Min == Max is a fixed value. */
struct FRange
{
    double Min = 0.0, Max = 0.0;
    bool Fixed() const { return Min == Max; }
    double Draw(FRandomStream& Random) const { return Fixed() ? Min : Random.FRandRange(Min, Max); }
};

/** One kind of object and how many of it. */
struct FObject
{
    FString Id;
    TArray<FString> Meshes;    // static mesh object paths to choose from, else
    TArray<FString> Classes;   // actor class paths to choose from
    TArray<FBox> LocalBoxes;   // per choice, its local bounds (from the mesh, else +-Radius), filled before solving
    FRange Count{1.0, 1.0};
    FRange X, Y, Z, Yaw, Scale{1.0, 1.0};
    bool bOnGround = true;     // its bottom set on the first thing below it (Z ignored); false: its centre at Z
    bool bMayOverlap = false;  // exempt from the overlap rule
    double Radius = 50.0;      // a class's half size, for overlaps and the ground
    FString Material;          // on a mesh object (else the editor's basic shape material)
    TArray<FString> Tags;
    int32 CountMin() const { return FMath::RoundToInt(Count.Min); }
    int32 CountMax() const { return FMath::RoundToInt(Count.Max); }
};

/** Every A instance must be from Min to Max units from every B instance across the ground (A == B: every pair of its own). */
struct FRequire
{
    FString A, B;
    double Min = 0.0, Max = TNumericLimits<double>::Max();
    FString Label() const;
};

struct FSpec
{
    FString Name;
    FBox Region = FBox(FVector(-1000.0, -1000.0, 0.0), FVector(1000.0, 1000.0, 1000.0)); // a range left out spans it
    TArray<FObject> Objects;
    TArray<FRequire> Requires;
    double LatticeCm = 0.0; // the step between the points objects stand on; 0: the region's longer side over 20
};

/** Where one object may stand: lattice columns X0..X1 and rows Y0..Y1, each moved by Sub (a fixed coordinate that
 *  falls between lattice points stands exactly there). */
struct FDomain
{
    int32 X0 = 0, X1 = 0, Y0 = 0, Y1 = 0;
    FVector2D Sub = FVector2D::ZeroVector;
    int32 Num() const { return (X1 - X0 + 1) * (Y1 - Y0 + 1); }
};

/** A scenario posed for the solver: its lattice and every object's domain on it. */
struct FProblem
{
    FSpec Spec;
    FVector2D Origin = FVector2D::ZeroVector; // the region's corner: lattice point (0, 0)
    double Step = 100.0;
    TArray<FDomain> Domains; // per object
    /** Where lattice point (X, Y) of Object lies across the ground, the variant moved by Offset. */
    FVector2D At(int32 Object, int32 X, int32 Y, const FVector& Offset) const;
};

/** An object's bounds seen from above, about its pivot. */
struct FPlan
{
    FVector2D Min = FVector2D::ZeroVector, Max = FVector2D::ZeroVector;
};

struct FPlaced
{
    int32 Object = 0;  // index into FSpec::Objects
    int32 Instance = 0;
    int32 Choice = 0;  // index into its Meshes or Classes
    FVector Location = FVector::ZeroVector;
    double Yaw = 0.0, Scale = 1.0;
    FPlan Plan;        // drawn with the choice, yaw and scale
    FIntPoint Point = FIntPoint::ZeroValue; // the lattice point it stands on
};

/** A variant before it is solved: every instance an object may have, its unspoken attributes drawn from Seed, and the
 *  ground under each point of each object set down on it. */
struct FDraw
{
    int32 Seed = 0;
    FVector Offset = FVector::ZeroVector;
    TArray<FPlaced> Instances;              // each object's CountMax instances, in order
    TArray<TMap<FIntPoint, double>> Ground; // per object on the ground: the top below each point that has one
};

enum class EOutcome : uint8
{
    Found,       // Placed meets every rule
    Impossible,  // no placement on the lattice meets the rules in Conflict
    Unsatisfied, // the same, but through an overlap rule, which is judged on half-step cells and on the sizes the seed
                 // drew: a finer lattice or another seed may meet them
    Timeout,     // none found within the budget, none proved impossible
    Error        // the solver failed, or a placement failed the check (Why)
};

struct FSolved
{
    EOutcome Outcome = EOutcome::Timeout;
    TArray<FPlaced> Placed;
    TArray<FString> Conflict; // the rules that cannot all hold, by label
    bool bMinimal = false;    // every rule in Conflict is needed for it (false when the budget ran out while shrinking)
    FString Why;
    double Seconds = 0.0;
};

/** The top of what stands below a point, searched from Top down to Bottom; false when nothing does. */
using FGround = TFunction<bool(const FVector2D& Point, double Top, double Bottom, double& OutZ)>;

/** A scenario from its JSON ({name, region, objects[], require[], latticeCm}), else false and why. */
bool Parse(const TSharedPtr<FJsonObject>& Json, FSpec& Out, FString& Error);

/** The lattice and domains of Spec, whose LocalBoxes are filled; false and why when the lattice is too fine for a side
 *  or the program it makes would ground more rules than fit a budget. */
bool Pose(const FSpec& Spec, FProblem& Out, FString& Error);

/** Variant Seed of Problem in the region moved by Offset: the drawn attributes and, by Ground, the top under every point
 *  of each object set down on it. False when Deadline (FPlatformTime seconds) passes first. */
bool Prepare(const FProblem& Problem, int32 Seed, const FVector& Offset, const FGround& Ground, double Deadline, FDraw& Out);

/** Draw solved within BudgetSeconds: its placement, or the rules that conflict. Touches nothing of the editor. */
FSolved Solve(const FProblem& Problem, const FDraw& Draw, double BudgetSeconds);

/** The rules Placed breaks on its real coordinates (count, region, ground, distance, overlap), by label; empty when it
 *  keeps them all. */
TArray<FString> Check(const FProblem& Problem, const FDraw& Draw, const TArray<FPlaced>& Placed);

/** The rule labels: what a conflict names. */
FString CountLabel(const FObject& Object);
FString GroundLabel(const FObject& Object);
FString OverlapLabel(const FObject& A, const FObject& B);

/** Seen from above, whether A at PA and B at PB overlap by more than they may touch (Slack widens what may touch). */
bool Overlaps(const FPlan& A, const FVector2D& PA, const FPlan& B, const FVector2D& PB, double Slack = 0.0);

/** Scenario files: a name of letters, digits and underscores under Saved/EngineWire/Scenarios. */
bool ValidName(const FString& Name);
bool Store(const FString& Name, const TSharedPtr<FJsonObject>& Scenario);
/** Whether a scenario file of that name is already kept. */
bool Stored(const FString& Name);
TSharedPtr<FJsonObject> Load(const FString& Name);

bool HandleGenerateScenario(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                            TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpScenario
