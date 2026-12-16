// prove_reachable's graph (McpReachGraph.h): standing points sampled on a grid by downward traces, grouped by what the
// pawn walks between, and the falls and jumps that carry it from one group to another, each jump swept as an arc with
// the pawn's capsule.

#include "Domains/AI/Reach/McpReachGraph.h"

#include "CollisionQueryParams.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/World.h"
#include "Foundation/Solvers/Anytime/McpWorldWatch.h"
#include "HAL/PlatformTime.h"

namespace McpReachGraphDetail
{
int32 Root(TArray<int32>& Parent, int32 At)
{
    while (Parent[At] != At)
    {
        Parent[At] = Parent[Parent[At]];
        At = Parent[At];
    }
    return At;
}

FCollisionQueryParams Params(const TArray<const AActor*>& Ignore)
{
    FCollisionQueryParams Out(SCENE_QUERY_STAT(McpProveReachable), false);
    for (const AActor* Actor : Ignore)
    {
        Out.AddIgnoredActor(Actor);
    }
    return Out;
}

// Whether the capsule flies the arc from A to B (feet) without hitting anything before it lands.
bool ArcClear(UWorld* World, const McpReach::FMover& Mover, const FVector& A, const FVector& B, const FCollisionQueryParams& Query)
{
    const FCollisionShape Capsule = FCollisionShape::MakeCapsule(Mover.Radius * 0.9, Mover.HalfHeight * 0.9);
    const FVector Up(0.0, 0.0, Mover.HalfHeight + 2.0);
    FVector Last = A + Up;
    const TArray<FVector> Points = McpReach::Arc(Mover, A, B, 8);
    for (int32 Index = 0; Index < Points.Num(); ++Index)
    {
        // The last leg ends on the landing, where the capsule touches the floor: it stops short of it.
        const FVector Next = Points[Index] + Up + (Index == Points.Num() - 1 ? FVector(0.0, 0.0, 4.0) : FVector::ZeroVector);
        if (World->SweepTestByChannel(Last, Next, FQuat::Identity, ECC_Pawn, Capsule, Query))
        {
            return false;
        }
        Last = Next;
    }
    return true;
}
// Whether the pawn walks from A to B (feet in neighbouring columns): its body, from a step above the higher foot to its
// top, swept between them hits nothing, so a wall thinner than a cell parts the two.
bool WalkClear(UWorld* World, const McpReach::FMover& Mover, const FVector& A, const FVector& B, const FCollisionQueryParams& Query)
{
    const double Half = FMath::Max(0.49 * (2.0 * Mover.HalfHeight - Mover.Step), Mover.Radius * 0.9);
    const FCollisionShape Body = FCollisionShape::MakeCapsule(Mover.Radius * 0.9, Half);
    const double Z = FMath::Max(A.Z, B.Z) + 2.0 * Mover.HalfHeight - Half - 1.0;
    return !World->SweepTestByChannel(FVector(A.X, A.Y, Z), FVector(B.X, B.Y, Z), FQuat::Identity, ECC_Pawn, Body, Query);
}
} // namespace McpReachGraphDetail

namespace McpReach
{
FGraph Build(UWorld* World, const FMover& Mover, const FBox& Bounds, int32 MaxCells, double DeadlineSeconds,
             const TArray<const AActor*>& Ignore, McpAnytime::FWorldWatch* Watch)
{
    using namespace McpReachGraphDetail;
    FGraph Graph;
    const FVector Size = Bounds.GetSize();
    Graph.Cell = FMath::Max(Mover.Radius * 1.5, FMath::Sqrt(Size.X * Size.Y / FMath::Max(MaxCells, 1)));
    const int32 Nx = FMath::Max(1, FMath::CeilToInt(Size.X / Graph.Cell));
    const int32 Ny = FMath::Max(1, FMath::CeilToInt(Size.Y / Graph.Cell));
    const FCollisionQueryParams Query = Params(Ignore);
    const FCollisionShape Capsule = FCollisionShape::MakeCapsule(Mover.Radius, Mover.HalfHeight);
    // Every floor in a column, top down, in two passes. First what stands over the area, from well above it, each
    // blocker passed to see the next (MaxHits at most), so that an area whose top cuts through a building does not start
    // the column inside it unseen. Then the area itself from just over its top with nothing passed over it ignored: a
    // mesh whose roof stands over the area still gives the floor inside it, and what stands over the area never uses up
    // the area's own layers. Past each blocker the column is traced on below it, so a floor under a ceiling, a bridge or
    // a balcony is sampled too (MaxLayers in the area at most): through the rest of a mesh whose collision is its own
    // one-sided triangles (a hollow building's floor under its roof), as a line from inside it meets none of its faces;
    // any other blocker is passed whole, as a line started inside a convex shape meets that shape at once.
    constexpr int32 MaxLayers = 4;
    constexpr int32 MaxHits = 12;
    TArray<TArray<int32, TInlineAllocator<2>>> At;
    At.SetNum(Nx * Ny);
    for (int32 Y = 0; Y < Ny && !Graph.bBudget; ++Y)
    {
        for (int32 X = 0; X < Nx && !Graph.bBudget; ++X)
        {
            TOptional<McpAnytime::FWorldWatch::FUse> Use;
            if (Watch) Use.Emplace(*Watch);
            if (Use.IsSet() && !*Use)
            {
                Graph.bBudget = true; // the world is gone
                break;
            }
            const FVector Column(Bounds.Min.X + (X + 0.5) * Graph.Cell, Bounds.Min.Y + (Y + 0.5) * Graph.Cell, 0.0);
            TArray<TWeakObjectPtr<UPrimitiveComponent>, TInlineAllocator<4>> Above;
            const double Sky = Bounds.Max.Z + 100000.0, Lid = Bounds.Max.Z + 1.0;
            double Top = Sky, From = Lid;
            FCollisionQueryParams Over = Query, Below = Query;
            FHitResult Hit;
            for (int32 Hits = 0; Hits < MaxHits && World->LineTraceSingleByChannel(Hit, FVector(Column.X, Column.Y, Top), FVector(Column.X, Column.Y, Lid), ECC_Pawn, Over) &&
                 Hit.Component.IsValid(); ++Hits)
            {
                Over.AddIgnoredComponent(Hit.Component.Get());
                Above.Add(Hit.Component);
                Top = Hit.ImpactPoint.Z;
            }
            for (int32 Layer = 0, Hits = 0; Layer < MaxLayers && Hits < MaxHits; ++Hits)
            {
                if (!World->LineTraceSingleByChannel(Hit, FVector(Column.X, Column.Y, From), FVector(Column.X, Column.Y, Bounds.Min.Z), ECC_Pawn, Below))
                {
                    break;
                }
                // A surface the pawn can stand on and fit above; one under a blocker it needs a capsule's height below it
                // (a surface coincident with the one above, such as two overlapping slabs, is that same floor).
                // And it must be under each blocker the column passed, not inside one (UnderAll): the capsule overlap
                // cannot see a capsule wholly inside a triangle mesh.
                const bool bInArea = Hit.ImpactPoint.Z <= Bounds.Max.Z;
                Layer += bInArea ? 1 : 0;
                const bool bUnder = bInArea && UnderAll(Above, Hit.ImpactPoint, Sky);
                const bool bRoom = bUnder && (Above.Num() == 0 || Top - Hit.ImpactPoint.Z >= 2.0 * Mover.HalfHeight);
                // Walkable as the character movement judges it: the surface's own slope override (a prop marked
                // Unwalkable) changes the pawn's floor angle there.
                const double WalkableZ = Hit.Component.IsValid() ? Hit.Component->GetWalkableSlopeOverride().ModifyWalkableFloorZ(Mover.WalkableZ) : Mover.WalkableZ;
                if (bRoom && Hit.ImpactNormal.Z >= WalkableZ &&
                    !World->OverlapBlockingTestByChannel(Hit.ImpactPoint + FVector(0.0, 0.0, Mover.HalfHeight + 3.0), FQuat::Identity, ECC_Pawn, Capsule, Query))
                {
                    At[Y * Nx + X].Add(Graph.Feet.Add(Hit.ImpactPoint));
                }
                if (!Hit.Component.IsValid())
                {
                    break;
                }
                const bool bThrough = OneSided(*Hit.Component);
                if (!bThrough)
                {
                    Below.AddIgnoredComponent(Hit.Component.Get());
                }
                Above.AddUnique(Hit.Component);
                Top = Hit.ImpactPoint.Z;
                From = Top - (bThrough ? 1.0 : 0.0);
            }
        }
    }
    // Walks: nodes in neighbouring columns a step apart in height, with nothing in the way, are one group; a node with a neighbouring column
    // holding no node a step from it is a ledge.
    TArray<int32> Parent;
    for (int32 Node = 0; Node < Graph.Feet.Num(); ++Node) Parent.Add(Node);
    static const TArray<int32, TInlineAllocator<2>> NoNodes;
    const auto Nodes = [&](int32 X, int32 Y) -> const TArray<int32, TInlineAllocator<2>>& { return X >= 0 && Y >= 0 && X < Nx && Y < Ny ? At[Y * Nx + X] : NoNodes; };
    TArray<int32> Ledges;
    for (int32 Y = 0; Y < Ny && !Graph.bBudget; ++Y)
    {
        for (int32 X = 0; X < Nx && !Graph.bBudget; ++X)
        {
            for (const int32 A : Nodes(X, Y))
            {
                TOptional<McpAnytime::FWorldWatch::FUse> Use;
                if (Watch) Use.Emplace(*Watch);
                if (Use.IsSet() && !*Use)
                {
                    Graph.bBudget = true; // the world is gone
                    break;
                }
                bool bLedge = false;
                for (int32 Dy = -1; Dy <= 1; ++Dy)
                {
                    for (int32 Dx = -1; Dx <= 1; ++Dx)
                    {
                        if (!Dx && !Dy) continue;
                        bool bWalk = false;
                        for (const int32 B : Nodes(X + Dx, Y + Dy))
                        {
                            if (FMath::Abs(Graph.Feet[B].Z - Graph.Feet[A].Z) <= Mover.Step + 1.0 && WalkClear(World, Mover, Graph.Feet[A], Graph.Feet[B], Query))
                            {
                                bWalk = true;
                                Parent[Root(Parent, A)] = Root(Parent, B);
                            }
                        }
                        bLedge |= !bWalk;
                    }
                }
                if (bLedge) Ledges.Add(A);
            }
        }
    }
    TMap<int32, int32> GroupOf;
    for (int32 Each = 0; Each < Graph.Feet.Num(); ++Each)
    {
        const int32 R = Root(Parent, Each);
        const int32* Known = GroupOf.Find(R);
        Graph.Group.Add(Known ? *Known : GroupOf.Add(R, Graph.GroupCount++));
    }
    Graph.Out.SetNum(Graph.GroupCount);
    Graph.Rim.Init(false, Graph.GroupCount);
    for (int32 Y = 0; Y < Ny; ++Y)
    {
        for (int32 X = 0; X < Nx; ++X)
        {
            for (const int32 On : Nodes(X, Y))
            {
                if (X == 0 || Y == 0 || X == Nx - 1 || Y == Ny - 1) Graph.Rim[Graph.Group[On]] = true;
            }
        }
    }
    // Falls and jumps from each ledge to the surfaces of other groups within reach of a fall from twice the apex.
    const double Radius = Reach(Mover, -2.0 * Apex(Mover) - 200.0);
    const int32 Span = FMath::CeilToInt(Radius / Graph.Cell);
    for (const int32 A : Ledges)
    {
        TOptional<McpAnytime::FWorldWatch::FUse> Use;
        if (Watch) Use.Emplace(*Watch);
        if (FPlatformTime::Seconds() > DeadlineSeconds || (Use.IsSet() && !*Use))
        {
            Graph.bBudget = true;
            break;
        }
        const FVector From = Graph.Feet[A];
        const int32 Ax = FMath::FloorToInt((From.X - Bounds.Min.X) / Graph.Cell);
        const int32 Ay = FMath::FloorToInt((From.Y - Bounds.Min.Y) / Graph.Cell);
        TMap<int32, FJump>& Out = Graph.Out[Graph.Group[A]];
        for (int32 Y = Ay - Span; Y <= Ay + Span; ++Y)
        {
            for (int32 X = Ax - Span; X <= Ax + Span; ++X)
            {
                for (const int32 B : Nodes(X, Y))
                {
                    if (Graph.Group[B] == Graph.Group[A] || Out.Contains(Graph.Group[B]))
                    {
                        continue;
                    }
                    const FVector To = Graph.Feet[B];
                    if (FVector::Dist2D(From, To) <= Reach(Mover, To.Z - From.Z) && ArcClear(World, Mover, From, To, Query))
                    {
                        Out.Add(Graph.Group[B], {A, B});
                    }
                }
            }
        }
    }
    return Graph;
}

bool ReachesRim(const FGraph& Graph, const TArray<bool>& Reached)
{
    for (int32 Group = 0; Group < Graph.Rim.Num() && Group < Reached.Num(); ++Group)
    {
        if (Graph.Rim[Group] && Reached[Group]) return true;
    }
    return false;
}

FBox Widen(const FBox& Bounds, double Grow)
{
    return FBox(Bounds.Min - FVector(Grow, Grow, 0.0), Bounds.Max + FVector(Grow, Grow, 0.0));
}

int32 NearestNode(const FGraph& Graph, const FVector& Point, double HalfHeight)
{
    int32 Best = INDEX_NONE;
    double BestDistance = TNumericLimits<double>::Max();
    for (int32 Node = 0; Node < Graph.Feet.Num(); ++Node)
    {
        const double Flat = FVector::Dist2D(Graph.Feet[Node], Point);
        const double Rise = FMath::Abs(Graph.Feet[Node].Z - Point.Z);
        if (Flat <= Graph.Cell * 1.5 && Rise <= HalfHeight * 2.5 && Flat + Rise < BestDistance)
        {
            Best = Node;
            BestDistance = Flat + Rise;
        }
    }
    return Best;
}
} // namespace McpReach
