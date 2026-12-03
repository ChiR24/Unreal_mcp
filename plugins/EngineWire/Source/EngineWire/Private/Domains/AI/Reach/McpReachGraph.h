#pragma once

#include "Domains/AI/Reach/McpReach.h"

class AActor;
class ACharacter;
class FJsonObject;
class FJsonValue;
class UPrimitiveComponent;
class UWorld;
struct FCollisionQueryParams;

// The surfaces a pawn stands on and the moves between them (McpReachGraph.cpp), for prove_reachable.
namespace McpAnytime
{
class FWorldWatch;
}

namespace McpReach
{
struct FJump
{
    int32 From = INDEX_NONE; // nodes
    int32 To = INDEX_NONE;
};

struct FGraph
{
    TArray<FVector> Feet;           // per node: where the feet stand
    TArray<int32> Group;            // per node: the walk-connected group it is in
    int32 GroupCount = 0;
    TArray<TMap<int32, FJump>> Out; // per group: the groups a fall or jump reaches, by the move that does
    TArray<bool> Rim;               // per group: it stands on the outermost cells sampled, so the floor may go on past them
    double Cell = 0.0;
    bool bBudget = false;           // the time ran out before every jump was tried
};

/** Whether a group Reached marks (per group) stands on the rim of the area sampled. */
bool ReachesRim(const FGraph& Graph, const TArray<bool>& Reached);

/** Bounds with Grow more on each side in X and Y, for another try when an answer may lie past the area sampled. */
ENGINEWIRE_API FBox Widen(const FBox& Bounds, double Grow);

/** Samples Bounds on a grid (cells at most MaxCells) and links what walks, falls and jumps between its surfaces. Off the
    game thread, Watch (watching Bounds) holds each column's and each ledge's queries as one use of the world, and the
    build stops, as when out of time, once the world is gone. */
ENGINEWIRE_API FGraph Build(UWorld* World, const FMover& Mover, const FBox& Bounds, int32 MaxCells, double DeadlineSeconds,
             const TArray<const AActor*>& Ignore, McpAnytime::FWorldWatch* Watch = nullptr);

/** The node nearest Point that stands within a cell and a capsule height of it; INDEX_NONE when none does. */
ENGINEWIRE_API int32 NearestNode(const FGraph& Graph, const FVector& Point, double HalfHeight);

/** The node a pawn whose feet are at Point starts from: the floor under them, no deeper than NearestNode reaches, and
 *  the nearest node the pawn walks or drops to from that floor; INDEX_NONE when nothing is under the feet or no node is
 *  a walk away. Feet inside a solid (the bottom of an actor named as the start) take the nearest node, as NearestNode. */
ENGINEWIRE_API int32 StartNode(UWorld* World, const FGraph& Graph, const FMover& Mover, const FVector& Point, const TArray<const AActor*>& Ignore);
} // namespace McpReach

namespace McpReachGraphDetail
{
// The graph's own queries (McpReachGraph.cpp), for the start StartNode resolves.
/** A query on the pawn's channel past the actors given. */
FCollisionQueryParams Params(const TArray<const AActor*>& Ignore);

/** Whether the pawn walks from A to B (feet in neighbouring columns): its body, from a step over the higher foot to its
 *  top, swept between them hits nothing. */
bool WalkClear(UWorld* World, const McpReach::FMover& Mover, const FVector& A, const FVector& B, const FCollisionQueryParams& Query);

// What a column judges the surfaces it meets by (McpReachSolids.cpp).
/** Whether a component's collision is its own one-sided triangles (complex as simple, not double-sided), as a hollow
 *  building's shell or a block made in the editor has: a line from inside one of its solids meets none of its faces. */
bool OneSided(UPrimitiveComponent& Component);

/** Whether Feet lies under each blocker in Above and inside none of them. A blocker of one-sided triangles is judged by
 *  how many of its solids stand round Feet: those over Feet show a face turned down to a line going up from it, and one
 *  turned up to a line coming down from High; those round it only the latter. Any other blocker has to show a line up
 *  from Feet its underside (a face turned down); started inside a convex shape, the line meets that shape at once. */
bool UnderAll(const TArray<TWeakObjectPtr<UPrimitiveComponent>, TInlineAllocator<4>>& Above, const FVector& Feet, double High);
} // namespace McpReachGraphDetail

// The pawn and the points prove_reachable and verify_lock_and_key read (McpReach.cpp).
namespace McpReachDetail
{
/** The pawn class's defaults: pawnClass, else the level's game mode's default pawn; null when it is no Character. */
ENGINEWIRE_API const ACharacter* PawnDefaults(UWorld* World, const TSharedPtr<FJsonObject>& Payload, FString& OutName);

/** The movement numbers of Pawn's CharacterMovementComponent and capsule, under World's gravity. */
ENGINEWIRE_API McpReach::FMover MoverOf(const ACharacter& Pawn, const UWorld& World);

/** Where Actor stands: the bottom and top of its colliding bounds, or its location when nothing of it collides. */
ENGINEWIRE_API void FeetOf(const AActor& Actor, FVector& OutBottom, FVector& OutTop);

/** A point from an actor's label (the bottom of its bounds; OutTop the top) or [x, y, z]. */
ENGINEWIRE_API bool PointOf(UWorld* World, const TSharedPtr<FJsonValue>& Value, FVector& OutPoint, FString& OutName, FVector* OutTop = nullptr);

/** V rounded to whole cm, as [x, y, z]. */
ENGINEWIRE_API TArray<TSharedPtr<FJsonValue>> Vec(const FVector& V);
} // namespace McpReachDetail
