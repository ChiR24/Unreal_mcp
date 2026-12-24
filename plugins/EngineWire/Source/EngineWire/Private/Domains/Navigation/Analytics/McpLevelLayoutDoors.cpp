// Doors, loops and route shares of the spaces of a sampled nav mesh (analyze_level_layout; see McpLevelLayout.h).
#include "Domains/Navigation/Analytics/McpLevelLayout.h"

#include "Foundation/Solvers/McpBetweenness.h"
#include "Foundation/Solvers/McpUnionFind.h"

namespace McpLevelLayout
{
namespace
{
struct FLayoutDoorSum
{
    FVector Sum = FVector::ZeroVector;
    int32 Crossings = 0;
    TSet<int32> SideA;
    TSet<int32> SideB;
};

// The doorways among Crossings, the sample edges that join two spaces (X in the lower one, Y in the higher): edges whose
// samples neighbour each other are one doorway, those with a wall between them are another.
TArray<FLayoutDoorSum> LayoutDoorways(const FGraph& Graph, const TArray<FIntPoint>& Crossings)
{
    TArray<int32> Samples;
    TMap<int32, int32> At; // sample -> its place in Samples
    for (const FIntPoint& Crossing : Crossings)
    {
        for (const int32 Sample : {Crossing.X, Crossing.Y})
        {
            if (!At.Contains(Sample))
            {
                At.Add(Sample, Samples.Num());
                Samples.Add(Sample);
            }
        }
    }
    TArray<int32> Parent;
    for (int32 Index = 0; Index < Samples.Num(); ++Index)
    {
        Parent.Add(Index);
    }
    for (int32 Index = 0; Index < Samples.Num(); ++Index)
    {
        for (const int32 Next : Graph.Adjacency[Samples[Index]])
        {
            if (const int32* Other = At.Find(Next))
            {
                const int32 Root = McpUnionFindRoot(Parent, Index);
                Parent[Root] = McpUnionFindRoot(Parent, *Other);
            }
        }
    }
    TArray<FLayoutDoorSum> Doorways;
    TMap<int32, int32> DoorwayOf; // root -> its doorway
    for (const FIntPoint& Crossing : Crossings)
    {
        const int32 Root = McpUnionFindRoot(Parent, At[Crossing.X]);
        const int32* Known = DoorwayOf.Find(Root);
        const int32 Doorway = Known ? *Known : DoorwayOf.Add(Root, Doorways.AddDefaulted());
        FLayoutDoorSum& Sum = Doorways[Doorway];
        Sum.Sum += (Graph.Points[Crossing.X] + Graph.Points[Crossing.Y]) * 0.5;
        ++Sum.Crossings;
        Sum.SideA.Add(Crossing.X);
        Sum.SideB.Add(Crossing.Y);
    }
    return Doorways;
}

// The parts of the space graph (its connected components), for its loop count.
int32 LayoutParts(const FLayout& Layout)
{
    TArray<bool> Seen;
    Seen.Init(false, Layout.Spaces.Num());
    int32 Parts = 0;
    for (int32 Seed = 0; Seed < Layout.Spaces.Num(); ++Seed)
    {
        if (Seen[Seed])
        {
            continue;
        }
        ++Parts;
        TArray<int32> Queue = {Seed};
        Seen[Seed] = true;
        for (int32 Head = 0; Head < Queue.Num(); ++Head)
        {
            for (const int32 Next : Layout.Spaces[Queue[Head]].Neighbours)
            {
                if (!Seen[Next])
                {
                    Seen[Next] = true;
                    Queue.Add(Next);
                }
            }
        }
    }
    return Parts;
}
} // namespace

void AddDoorsAndShares(const FGraph& Graph, FLayout& Layout)
{
    Layout.Doors.Reset();
    for (FSpace& Space : Layout.Spaces)
    {
        Space.Neighbours.Reset();
        Space.Doorways = 0;
    }
    TMap<FIntPoint, TArray<FIntPoint>> Crossings; // (lower space, higher space) -> the sample edges between them
    for (int32 Node = 0; Node < Graph.Points.Num(); ++Node)
    {
        for (const int32 Next : Graph.Adjacency[Node])
        {
            const int32 A = Layout.SpaceOf[Node];
            const int32 B = Layout.SpaceOf[Next];
            if (Next < Node || A == B)
            {
                continue; // each edge once, and only those between two spaces
            }
            Crossings.FindOrAdd(FIntPoint(FMath::Min(A, B), FMath::Max(A, B))).Add(A < B ? FIntPoint(Node, Next) : FIntPoint(Next, Node));
        }
    }
    TArray<FIntPoint> Pairs;
    Crossings.GetKeys(Pairs);
    Pairs.Sort([](const FIntPoint& L, const FIntPoint& R) { return L.X != R.X ? L.X < R.X : L.Y < R.Y; });
    TArray<McpBetweenness::FEdge> Edges;
    for (const FIntPoint& Pair : Pairs)
    {
        FSpace& A = Layout.Spaces[Pair.X];
        FSpace& B = Layout.Spaces[Pair.Y];
        A.Neighbours.Add(Pair.Y);
        B.Neighbours.Add(Pair.X);
        for (const FLayoutDoorSum& Sum : LayoutDoorways(Graph, Crossings[Pair]))
        {
            FDoor Door;
            Door.A = Pair.X;
            Door.B = Pair.Y;
            Door.Location = Sum.Sum / Sum.Crossings;
            Door.WidthCells = FMath::Min(Sum.SideA.Num(), Sum.SideB.Num()); // the wider side counts the corners' diagonals too
            Layout.Doors.Add(Door);
            ++A.Doorways;
            ++B.Doorways;
            Edges.Add({Door.A, Door.B, FVector::Dist(A.Center, Door.Location) + FVector::Dist(Door.Location, B.Center)});
        }
    }
    Layout.Loops = Layout.Doors.Num() - Layout.Spaces.Num() + LayoutParts(Layout);

    TArray<double> Weight;
    for (const FSpace& Space : Layout.Spaces)
    {
        Weight.Add(Space.Nodes.Num());
    }
    const McpBetweenness::FResult Shares = McpBetweenness::Compute(Layout.Spaces.Num(), Edges, Weight);
    for (int32 Space = 0; Space < Layout.Spaces.Num(); ++Space)
    {
        Layout.Spaces[Space].PassShare = Shares.NodeShare[Space];
    }
    for (int32 Door = 0; Door < Layout.Doors.Num(); ++Door)
    {
        Layout.Doors[Door].Share = Shares.EdgeShare[Door];
    }
}
} // namespace McpLevelLayout
