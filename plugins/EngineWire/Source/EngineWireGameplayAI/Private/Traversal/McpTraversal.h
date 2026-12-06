// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "CollisionQueryParams.h"

class AActor;
class FJsonObject;
class FJsonValue;
class UClass;
class UEngineWireSubsystem;
class FMcpBridgeWebSocket;
class UWorld;

// Parkour and traversal: where a character can go by walking, jumping and dropping, judged from its own movement (a
// Character's CharacterMovementComponent or a Mover pawn's CharacterMoverComponent with its CommonLegacyMovementSettings).
// A jump is a projectile: it leaves the floor with the jump's upward speed and any level speed up to the character's top
// speed, falls under the level's gravity, and lands on the way down; it counts only when the character's capsule, swept
// along that arc, touches nothing before it lands. The level is sampled into floors a capsule stands on, the floors a
// step apart join into platforms, and the jumps and drops between platforms make a directed graph.
namespace McpTraversal
{
struct FMoves
{
	double RadiusCm = 34.0;
	double HalfHeightCm = 88.0;
	double SpeedCmS = 600.0;       // the most level speed a jump leaves with
	double JumpCmS = 420.0;        // the upward speed a jump leaves with
	double GravityCmS2 = 980.0;    // downward
	double StepCm = 45.0;
	double WalkableZ = 0.71;       // the cosine of the steepest walkable slope
	double MaxDropCm = 0.0;        // the highest fall survived; 0 when any is
	FString Source;                // CharacterMovement, Mover or given
	double Apex() const { return JumpCmS * JumpCmS / (2.0 * GravityCmS2); }
};

/** The moves of the character named by the request's character (a Blueprint or class path, or a placed actor's label)
 *  with its moves object's fields over them (radiusCm, halfHeightCm, speedCmS, jumpCmS, gravityCmS2, stepCm,
 *  walkableDeg, maxDropCm). False with Code and Error. */
bool MovesFrom(UWorld* World, const TSharedPtr<FJsonObject>& Payload, FMoves& Out, FString& Code, FString& Error);

/** The moves of Class (or of Instance, a placed one): false when it has neither movement component. */
bool ReadMoves(UWorld* World, UClass* Class, const AActor* Instance, FMoves& Out);

/** The time a hop leaving with upward speed Vz takes to come down Dz higher (negative: lower), on the way down; false
 *  when the arc never reaches Dz. */
bool LandingSeconds(double Vz, double Dz, double Gravity, double& Seconds);

struct FArc
{
	bool bOk = false;
	bool bJump = true;              // jumped, else walked off the edge
	FVector From = FVector::ZeroVector;  // feet at take-off and at landing
	FVector To = FVector::ZeroVector;
	FVector Velocity = FVector::ZeroVector;
	double Seconds = 0.0;
	double Effort = 0.0;            // the larger share used of top speed and of jump height (1 is the limit)
	FString Problem;                // too_high, too_far, blocked, fatal_drop
	double ShortCm = 0.0;           // too_high: the height missing; too_far: the reach missing
	FVector Hit = FVector::ZeroVector;   // blocked: where the capsule meets the level
};

/** The hop from From to To (feet on floors): the easier of a jump and, going down, a walk off the edge, each first by
 *  the numbers and then swept. */
FArc Leap(UWorld* World, const FMoves& Moves, const FVector& From, const FVector& To, const FCollisionQueryParams& Params);

/** The query the sweeps use: complex off, every pawn ignored. */
FCollisionQueryParams QueryParams(UWorld* World);

struct FFloor
{
	FVector At = FVector::ZeroVector;
	int32 Cell = INDEX_NONE;
	int32 Platform = INDEX_NONE;
	uint8 Sides = 0;                // bit per side (+x, +y, -x, -y) a neighbour cell is walked to from; short of all four is an edge
	AActor* Actor = nullptr;
};

struct FPlatform
{
	FBox Box = FBox(ForceInit);
	TArray<int32> Floors;
	TArray<int32> Edge;
	AActor* Actor = nullptr;        // what most of it stands on
	FString Name() const;
};

struct FSurvey
{
	FMoves Moves;
	FBox Area = FBox(ForceInit);
	double CellCm = 0.0;
	int32 Width = 0;
	int32 Height = 0;
	TArray<FFloor> Floors;
	TArray<TArray<int32>> ByCell;
	TArray<FPlatform> Platforms;
	double Deadline = 0.0;  // FPlatformTime::Seconds() past which the survey and Link stop: they run on the game thread
	int32 CellOf(const FVector& Point) const;
	/** The floor under or nearest Feet, within Cm across and a step up or down; INDEX_NONE when none. */
	int32 FloorNear(const FVector& Feet, double Cm) const;
	/** The floor on top of Actor nearest its middle; INDEX_NONE when it has none. */
	int32 FloorOn(const AActor* Actor) const;
};

/** Floors every CellCm over Area (complex traces straight down, kept where the slope is walkable and the capsule fits),
 *  joined into platforms. False with Error when Area holds more than MaxCells cells, or the traces pass SurveySeconds. */
bool Survey(UWorld* World, const FMoves& Moves, const FBox& Area, double CellCm, FSurvey& Out, FString& Error, int32 MaxCells = 400000);

/** How long a survey and its links may hold the editor. */
constexpr double SurveySeconds = 60.0;

struct FGraph
{
	TArray<FArc> Edges;
	TArray<TPair<int32, int32>> Ends;       // platforms each edge joins
	TArray<TArray<int32>> Out;              // the edges leaving each platform
	TMap<TPair<int32, int32>, FArc> Nearest; // the closest failed attempt between platforms with no edge
	bool bTimedOut = false;                  // Link passed the survey's deadline: the edges are not all found
	const FArc* Between(int32 From, int32 To) const;
};

/** The jumps and drops between the survey's platforms: for each pair, the three easiest take-off and landing floors
 *  on their edges are swept and the first that clears is the edge. */
FGraph Link(UWorld* World, const FSurvey& Survey);

/** Hops from Start to every platform (-1: unreachable), with the edge each is first reached by. */
TArray<int32> Reach(const FGraph& Graph, int32 Platforms, int32 Start, TArray<int32>& Via);

/** A short account of why To cannot be reached from any platform in From (the closest attempt). */
TSharedPtr<FJsonObject> Explain(const FSurvey& Survey, const FGraph& Graph, const TArray<int32>& Hops, int32 To);

/** An arc as a report row. */
TSharedPtr<FJsonObject> ArcJson(const FArc& Arc);

/** A point or an actor named in a request ([x, y, z] or a label). */
struct FMark
{
	FVector At = FVector::ZeroVector;
	AActor* Actor = nullptr;
};
bool Locate(UWorld* World, const TSharedPtr<FJsonValue>& Value, FMark& Out, FString& Error);

/** The floor a mark stands for: the top of an actor (not a pawn or player start), else the floor at the point. */
int32 FloorOf(const FSurvey& S, const FMark& Mark);

/** A problem row (check, count, text, at), when At has any. */
void AddProblem(TArray<TSharedPtr<FJsonValue>>& Problems, const TCHAR* Check, const FString& Text, const TArray<TSharedPtr<FJsonValue>>& At);
TSharedPtr<FJsonValue> AsValue(const TSharedPtr<FJsonObject>& Object);

/** A route's hops into Result's route and Arcs; off_floor, no_hop and skippable into Problems. */
void JudgeRoute(const FSurvey& S, const FGraph& G, const TArray<FMark>& Route, TArray<FArc>& Arcs, const TSharedPtr<FJsonObject>& Result,
	TArray<TSharedPtr<FJsonValue>>& Problems);

/** A stored course's hops swept again: stale into Problems. */
void JudgeCourse(UWorld* World, const FSurvey& S, const AActor* Course, const TArray<FArc>& Stored, const TSharedPtr<FJsonObject>& Result,
	TArray<TSharedPtr<FJsonValue>>& Problems);

/** manage_ai verify_traversal, a payload judged: false with Code and Message when it cannot be judged. */
struct FVerdict
{
	TSharedPtr<FJsonObject> Result;
	FString Message;
	FString Code;
	bool bOk = false;
	TArray<FArc> Route;             // the route's hops, in order (walks have bOk and no velocity)
};
bool Judge(UWorld* World, const TSharedPtr<FJsonObject>& Payload, FVerdict& Out);

/** The stored course's hops on the actor (CourseTakeoff, CourseVelocity, CourseLanding). */
bool WriteCourse(AActor* Course, const TArray<FArc>& Hops, const FMoves& Moves);
bool ReadCourse(const AActor* Course, TArray<FArc>& Hops);

bool HandleVerifyTraversal(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleBuildParkourCourse(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpTraversal
