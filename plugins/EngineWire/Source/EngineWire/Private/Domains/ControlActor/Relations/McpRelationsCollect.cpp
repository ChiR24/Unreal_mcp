// Copyright (c) 2025 EngineWire Contributors
//
// The scene describe_relations, expect and arrange judge (McpRelations.h CollectItems). An area, or actors named with
// no area, reads only the actors the world graph's grid (inspect query_world) puts near: a 20,000-actor level is not
// walked, its every actor's drawn bounds and footprint read, to judge the few around one prop. With neither, the scene is
// the level's largest actors, read in full.

#include "Domains/ControlActor/Relations/McpRelations.h"

#include "Components/StaticMeshComponent.h"
#include "Domains/ControlActor/McpActorSupport.h"
#include "Domains/ControlActor/Placement/McpPlacementMount.h"
#include "Domains/Inspect/World/McpWorldGraph.h"
#include "Engine/StaticMesh.h"
#include "EngineUtils.h"
#include "Foundation/McpCapabilityPrincipal.h"

namespace McpRelations
{
namespace
{
// The grid's boxes take every primitive and the drawn bounds only the drawn ones, so a box at the edge of the area by
// one may be inside it by the other: candidates are taken this much wider and judged on their drawn bounds.
constexpr double Slack = 200.0;

FString ShapeOf(const AActor* Actor, const FBox& Box)
{
    const UStaticMeshComponent* Root = Cast<UStaticMeshComponent>(Actor->GetRootComponent());
    const FVector Size = Box.GetSize() / 5.0;
    return FString::Printf(TEXT("%s %s %.0f %.0f %.0f"), *Actor->GetClass()->GetName(),
                           Root && Root->GetStaticMesh() ? *Root->GetStaticMesh()->GetName() : TEXT("-"),
                           FMath::Max(Size.X, Size.Y), FMath::Min(Size.X, Size.Y), Size.Z);
}

FBox ItemBox(AActor* Actor)
{
    return Actor->IsHidden() || McpPlacement::IsBoundsOnlyActor(Actor) || !McpCapabilityPrincipal::ActiveRequestPermitsObject(Actor)
        ? FBox(ForceInit) : McpPlacement::DrawnBounds(*Actor);
}
} // namespace

// The items, named as replies name actors (the label, or the object name when another actor shares the label).
TArray<FItem> CollectItems(UWorld* World, const TSet<AActor*>& Named, bool bArea, const FVector& Center, double Radius,
                           int32 MaxActors, int32& OutInScope)
{
    // Where the scene is centred: the area's centre, the named actors' middle, or nowhere (the largest are judged).
    const bool bNear = bArea || Named.Num() > 0;
    FVector Focus = Center;
    TArray<AActor*> Candidates;
    int32 LevelCount = 0;
    if (bNear)
    {
        McpWorldGraph::FGraph& Graph = McpWorldGraph::FGraph::For(World);
        const auto Any = [](const McpWorldGraph::FObject&) { return true; };
        TArray<int32> Found;
        if (bArea)
        {
            Found = Graph.Within(FBox::BuildAABB(Center, FVector(Radius + Slack)), Any);
        }
        else
        {
            FBox Union(ForceInit);
            for (AActor* Actor : Named)
            {
                Union += McpPlacement::DrawnBounds(*Actor);
            }
            Focus = Union.IsValid ? Union.GetCenter() : Focus;
            // Hidden and bounds-only actors drop out below; a few more than the cap leave room for them.
            for (const TPair<int32, double>& Hit : Graph.Near(Focus, -1.0, MaxActors + Named.Num() + 64, Any))
            {
                Found.Add(Hit.Key);
            }
            LevelCount = Graph.Objects.FilterByPredicate([](const McpWorldGraph::FObject& O) { return O.bLive; }).Num();
        }
        for (int32 Index : Found)
        {
            if (AActor* Actor = Graph.Objects[Index].Actor.Get())
            {
                Candidates.AddUnique(Actor);
            }
        }
        for (AActor* Actor : Named)
        {
            Candidates.AddUnique(Actor);
        }
    }
    TMap<FString, int32> Labels;
    for (TActorIterator<AActor> It(World); It; ++It)
    {
        ++Labels.FindOrAdd(It->GetActorLabel().ToLower());
        if (!bNear)
        {
            Candidates.Add(*It);
        }
    }
    TArray<FItem> Items;
    for (AActor* Actor : Candidates)
    {
        const FBox Box = IsValid(Actor) ? ItemBox(Actor) : FBox(ForceInit);
        if (!Box.IsValid || Box.GetExtent().GetMax() < 1.0 ||
            (bArea && !Named.Contains(Actor) && Box.ComputeSquaredDistanceToPoint(Center) > Radius * Radius))
        {
            continue;
        }
        FItem& Item = Items.AddDefaulted_GetRef();
        Item.Actor = Actor;
        Item.Box = Box;
    }
    OutInScope = FMath::Max(Items.Num(), LevelCount);
    if (Items.Num() > MaxActors)
    {
        Items.StableSort([&Named, bNear, &Focus](const FItem& A, const FItem& B) {
            const bool bNamedA = Named.Contains(A.Actor);
            if (bNamedA != Named.Contains(B.Actor))
            {
                return bNamedA;
            }
            return bNear ? A.Box.ComputeSquaredDistanceToPoint(Focus) < B.Box.ComputeSquaredDistanceToPoint(Focus)
                         : A.Box.GetVolume() > B.Box.GetVolume();
        });
        // mcp-cap: reported (InScope counts every actor in reach; describe_relations answers truncated, arrange sceneTruncated)
        Items.SetNum(MaxActors);
    }
    // Names, shapes and footprints only for the actors judged.
    for (FItem& Item : Items)
    {
        Item.Name = Labels.FindRef(Item.Actor->GetActorLabel().ToLower()) > 1 ? Item.Actor->GetName() : Item.Actor->GetActorLabel();
        Item.bGround = McpPlacement::McpIsGroundLike(Item.Actor);
        Item.Shape = ShapeOf(Item.Actor, Item.Box);
        Item.Print = DrawnFootprint(*Item.Actor);
    }
    return Items;
}
} // namespace McpRelations
