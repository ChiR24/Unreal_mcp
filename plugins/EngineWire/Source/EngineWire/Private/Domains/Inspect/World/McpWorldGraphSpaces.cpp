// Copyright (c) 2025 EngineWire Contributors
//
// Layers 2 to 4 of the world graph (McpWorldGraph.h): places and rooms from the nav mesh, as analyze_level_layout reads
// them, and the buildings and outdoor areas those rooms join into. Built on the first question that needs them; built
// again when the nav mesh's polygons changed since (a fingerprint of every tile's polygon centres), or when the sweep
// saw a floor, wall or roof (ShapesSpaces) added, moved or removed where they were sampled.

#include "Domains/Inspect/World/McpWorldGraph.h"

#include "Engine/World.h"
#include "HAL/PlatformTime.h"
#include "NavMesh/RecastNavMesh.h"
#include "NavigationSystem.h"

namespace McpWorldGraph
{
namespace
{
constexpr double RoomWidthCm = 400.0;
constexpr double RoofReachCm = 5000.0; // a space with something solid this far above its middle is under a roof
constexpr double StandRiseCm = 300.0;  // how far above its floor a point may be and still stand on it
}

uint32 FGraph::NavFingerprint() const
{
    UWorld* W = World.Get();
    const UNavigationSystemV1* Nav = W ? FNavigationSystem::GetCurrent<UNavigationSystemV1>(W) : nullptr;
    uint32 Hash = 0;
    if (!Nav)
    {
        return Hash;
    }
    for (const ANavigationData* Data : Nav->NavDataSet)
    {
        const ARecastNavMesh* Recast = Cast<ARecastNavMesh>(Data);
        if (!Recast)
        {
            continue;
        }
        TArray<FNavPoly> Polys;
#if MCP_HAS_NAV_TILE_REFS
        TArray<FNavTileRef> Tiles;
        Recast->GetAllNavMeshTiles(Tiles);
#else
        TArray<int32> Tiles;
        for (int32 Tile = 0; Tile < Recast->GetNavMeshTilesCount(); ++Tile)
        {
            Tiles.Add(Tile);
        }
#endif
        for (const auto Tile : Tiles)
        {
            Polys.Reset();
            Recast->GetPolysInTile(Tile, Polys);
            Hash = HashCombine(Hash, ::GetTypeHash(Polys.Num()));
            for (const FNavPoly& Poly : Polys)
            {
                Hash = HashCombine(Hash, HashCombine(::GetTypeHash(FMath::RoundToInt(Poly.Center.X)),
                    HashCombine(::GetTypeHash(FMath::RoundToInt(Poly.Center.Y)), ::GetTypeHash(FMath::RoundToInt(Poly.Center.Z)))));
            }
        }
    }
    return Hash;
}

bool FGraph::SpacesStale() const
{
    return SpacesBuiltAt < 0.0 || bSpacesDirty || NavFingerprint() != SpacesNav;
}

bool FGraph::EnsureSpaces(FString& OutCode, FString& OutMessage)
{
    UWorld* W = World.Get();
    const UNavigationSystemV1* Nav = W ? FNavigationSystem::GetCurrent<UNavigationSystemV1>(W) : nullptr;
    Stats.SpacesAgeSeconds = SpacesBuiltAt < 0.0 ? -1.0 : FPlatformTime::Seconds() - SpacesBuiltAt;
    if (!SpacesStale())
    {
        return true;
    }
    const uint32 Fingerprint = NavFingerprint();
    if (!Nav || !Nav->GetNavigableWorldBounds().IsValid)
    {
        OutCode = TEXT("NAV_DATA_MISSING");
        OutMessage = TEXT("The level has no nav mesh to read rooms from: put a Nav Mesh Bounds Volume round the walkable area and build it (manage_ai rebuild_navigation).");
        return false;
    }
    const double Start = FPlatformTime::Seconds();
    McpLevelLayout::FSampleSpec Spec;
    Spec.Area = Nav->GetNavigableWorldBounds();
    // A metre apart however large the level: the places layer is built once and kept, so it may take a second.
    Spec.CellCm = 100.0;
    Spec.MaxNodes = 400000;
    Spec.MaxProbes = 1500000.0;
    McpLevelLayout::FGraph Sampled;
    if (!McpLevelLayout::Sample(W, Spec, Sampled, OutCode, OutMessage))
    {
        return false;
    }
    Places = MoveTemp(Sampled);
    PlacesArea = Spec.Area;
    // A roof is traced for from 200 cm over a place up to RoofReachCm over that (BuildAreas).
    SpacesReach = FBox(PlacesArea.Min, PlacesArea.Max + FVector(0.0, 0.0, 200.0 + RoofReachCm));
    Layout = McpLevelLayout::Spaces(Places, FMath::Max(1, FMath::RoundToInt(RoomWidthCm / Places.CellCm))); // with its doors
    PlaceCells.Reset();
    for (int32 Node = 0; Node < Places.Cells.Num(); ++Node)
    {
        PlaceCells.FindOrAdd(Places.Cells[Node]).Add(Node);
    }
    BuildAreas();
    for (FObject& Object : Objects)
    {
        Object.bPlaced = false;
    }
    SpacesNav = Fingerprint;
    bSpacesDirty = false;
    SpacesBuiltAt = FPlatformTime::Seconds();
    Stats.SpacesAgeSeconds = 0.0;
    Stats.SpacesBuildMs = (SpacesBuiltAt - Start) * 1000.0;
    return true;
}

void FGraph::BuildAreas()
{
    UWorld* W = World.Get();
    TArray<bool> Covered;
    Covered.Init(false, Layout.Spaces.Num());
    for (int32 Space = 0; Space < Layout.Spaces.Num(); ++Space)
    {
        const int32 Node = Layout.Spaces[Space].Deepest;
        if (W && Places.Points.IsValidIndex(Node))
        {
            const FVector From = Places.Points[Node] + FVector(0, 0, 200.0);
            FHitResult Hit;
            Covered[Space] = W->LineTraceSingleByChannel(Hit, From, From + FVector(0, 0, RoofReachCm), ECC_Visibility);
        }
    }
    // Rooms join through their doors into one area while both are under a roof or both are open to the sky.
    AreaOf.Init(INDEX_NONE, Layout.Spaces.Num());
    Areas.Reset();
    for (int32 Seed = 0; Seed < Layout.Spaces.Num(); ++Seed)
    {
        if (AreaOf[Seed] != INDEX_NONE)
        {
            continue;
        }
        FArea& Area = Areas.AddDefaulted_GetRef();
        Area.bCovered = Covered[Seed];
        TArray<int32> Stack = {Seed};
        AreaOf[Seed] = Areas.Num() - 1;
        while (Stack.Num())
        {
            const int32 Space = Stack.Pop();
            Area.Spaces.Add(Space);
            for (const int32 Node : Layout.Spaces[Space].Nodes)
            {
                Area.Bounds += Places.Points[Node];
            }
            for (const int32 Next : Layout.Spaces[Space].Neighbours)
            {
                if (AreaOf[Next] == INDEX_NONE && Covered[Next] == Area.bCovered)
                {
                    AreaOf[Next] = Areas.Num() - 1;
                    Stack.Add(Next);
                }
            }
        }
    }
}

int32 FGraph::SpaceAt(const FVector& Point) const
{
    if (Places.Points.Num() == 0 || !PlacesArea.IsValid)
    {
        return INDEX_NONE;
    }
    const FIntPoint Cell(FMath::RoundToInt((Point.X - PlacesArea.Min.X) / Places.CellCm), FMath::RoundToInt((Point.Y - PlacesArea.Min.Y) / Places.CellCm));
    int32 Best = INDEX_NONE;
    double BestScore = TNumericLimits<double>::Max();
    for (int32 DX = -1; DX <= 1; ++DX)
        for (int32 DY = -1; DY <= 1; ++DY)
        {
            const TArray<int32>* Nodes = PlaceCells.Find(Cell + FIntPoint(DX, DY));
            for (const int32 Node : Nodes ? *Nodes : TArray<int32>())
            {
                // The floor under the point: at most StandRiseCm below it, a little above for a foot on a step.
                const double Rise = Point.Z - Places.Points[Node].Z;
                if (Rise < -50.0 || Rise > StandRiseCm)
                {
                    continue;
                }
                const double Score = FVector::Dist2D(Point, Places.Points[Node]) + 0.1 * FMath::Abs(Rise);
                if (Score < BestScore)
                {
                    BestScore = Score;
                    Best = Node;
                }
            }
        }
    return Best == INDEX_NONE || !Layout.SpaceOf.IsValidIndex(Best) ? INDEX_NONE : Layout.SpaceOf[Best];
}

int32 FGraph::SpaceOf(int32 Index)
{
    FObject& Object = Objects[Index];
    if (!Object.bPlaced)
    {
        // An object stands where the middle of its underside is; a wall taller than a storey still names its floor.
        const FVector Foot(Object.Box.GetCenter().X, Object.Box.GetCenter().Y, Object.Box.Min.Z + 10.0);
        Object.Space = SpaceAt(Foot);
        Object.bPlaced = true;
    }
    return Object.Space;
}

bool FGraph::Route(int32 From, int32 To, TArray<int32>& OutSpaces, TArray<int32>& OutDoors, double& OutCm) const
{
    const int32 N = Layout.Spaces.Num();
    if (!Layout.Spaces.IsValidIndex(From) || !Layout.Spaces.IsValidIndex(To))
    {
        return false;
    }
    TArray<double> Dist;
    Dist.Init(TNumericLimits<double>::Max(), N);
    TArray<int32> ViaDoor, Prev;
    ViaDoor.Init(INDEX_NONE, N);
    Prev.Init(INDEX_NONE, N);
    TArray<FVector> At;
    At.Init(FVector::ZeroVector, N);
    Dist[From] = 0.0;
    At[From] = Layout.Spaces[From].Center;
    TArray<bool> Done;
    Done.Init(false, N);
    for (;;)
    {
        int32 U = INDEX_NONE;
        for (int32 I = 0; I < N; ++I)
        {
            if (!Done[I] && Dist[I] < TNumericLimits<double>::Max() && (U == INDEX_NONE || Dist[I] < Dist[U]))
            {
                U = I;
            }
        }
        if (U == INDEX_NONE || U == To)
        {
            break;
        }
        Done[U] = true;
        for (int32 D = 0; D < Layout.Doors.Num(); ++D)
        {
            const McpLevelLayout::FDoor& Door = Layout.Doors[D];
            const int32 V = Door.A == U ? Door.B : (Door.B == U ? Door.A : INDEX_NONE);
            // A walk enters a space at the door it came through and leaves at the next.
            const double Cost = V == INDEX_NONE ? 0.0 : Dist[U] + FVector::Dist(At[U], Door.Location);
            if (V != INDEX_NONE && !Done[V] && Cost < Dist[V])
            {
                Dist[V] = Cost;
                Prev[V] = U;
                ViaDoor[V] = D;
                At[V] = Door.Location;
            }
        }
    }
    if (Dist[To] == TNumericLimits<double>::Max())
    {
        return false;
    }
    OutCm = Dist[To] + FVector::Dist(At[To], Layout.Spaces[To].Center);
    for (int32 S = To; S != INDEX_NONE; S = Prev[S])
    {
        OutSpaces.Insert(S, 0);
        if (ViaDoor[S] != INDEX_NONE)
        {
            OutDoors.Insert(ViaDoor[S], 0);
        }
    }
    return true;
}
}
