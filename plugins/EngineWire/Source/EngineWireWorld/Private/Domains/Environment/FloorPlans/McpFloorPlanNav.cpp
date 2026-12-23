// Copyright (c) 2025 EngineWire Contributors
//
// compile_floor_plan's hold on the level's navigation (McpFloorPlan.h). The proof walks the shell on a nav mesh of its
// own; the level's nav mesh must cover the shell and stack as many layers per tile as it does, or Recast drops the
// tiles past its budget ("tile limit reached") and rooms of a stacked building have no nav mesh at all. A level Recast
// nav mesh holds the tile cells it counts for its bounds times AverageLayersPerTile (default 3; a three-storey shell
// with a roof stacks 4 or 5, and bounds straddling tile edges span more tiles than counted), or a fixed TilePoolSize.

#include "Domains/Environment/FloorPlans/McpFloorPlan.h"

#include "Domains/Volume/McpVolumeGeometry.h"
#include "EngineUtils.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "NavMesh/NavMeshBoundsVolume.h"
#include "NavMesh/RecastNavMesh.h"
#include "NavigationSystem.h"

namespace McpFloorPlan
{
namespace
{
FBox ShellBox(const TArray<FPiece>& Pieces)
{
    FBox Out(ForceInit);
    for (const FPiece& P : Pieces) Out += FBox(P.Center - 0.5 * P.Size, P.Center + 0.5 * P.Size); // a ramp's slant length over-covers it
    return Out;
}

// The tile cells Recast budgets for a bounds box (CalculateMaxTilesCount): its size over the tile side, plus one, per axis;
// a box straddling tile edges spans a tile more than that on each axis it straddles.
int32 GridCells(const FBox& Box, double Tile)
{
    const int64 Side = FMath::Max<int64>(1, static_cast<int64>(Tile));
    return static_cast<int32>((FMath::CeilToInt(Box.GetSize().X) / Side + 1) * (FMath::CeilToInt(Box.GetSize().Y) / Side + 1));
}
} // namespace

FLevelNav FitLevelNav(UWorld* World, const TArray<FPiece>& Pieces, const FReachProof& Reach, const FString& Name, const FName& Tag, bool bApply)
{
    FLevelNav Out;
    UNavigationSystemV1* Nav = World ? FNavigationSystem::GetCurrent<UNavigationSystemV1>(World) : nullptr;
    if (!Nav || Pieces.Num() == 0)
    {
        Out.Why = TEXT("the level has no navigation system");
        return Out;
    }
    // A bounds volume over the whole shell, or one added round it (a storey above the last floor's head room too).
    const FBox Shell = ShellBox(Pieces).ExpandBy(FVector(50.0, 50.0, 100.0));
    FBox Cover = Shell;
    for (TActorIterator<ANavMeshBoundsVolume> It(World); It && Out.Bounds.IsEmpty(); ++It)
    {
        if (It->GetComponentsBoundingBox(true).IsInside(Shell))
        {
            Out.Bounds = It->GetActorLabel();
            Cover = It->GetComponentsBoundingBox(true);
        }
    }
    if (Out.Bounds.IsEmpty() && bApply)
    {
        FActorSpawnParameters Params;
        ANavMeshBoundsVolume* Volume = World->SpawnActor<ANavMeshBoundsVolume>(ANavMeshBoundsVolume::StaticClass(), FTransform(Shell.GetCenter()), Params);
        if (Volume && VolumeHelpers::CreateBoxBrushForVolume(Volume, Shell.GetExtent()))
        {
            Volume->Modify();
            Volume->SetActorLabel(Name + TEXT("_NavBounds"));
            Volume->SetFolderPath(FName(*(TEXT("Buildings/") + Name)));
            Volume->Tags.AddUnique(Tag);
            Nav->OnNavigationBoundsUpdated(Volume);
            Out.Bounds = Volume->GetActorLabel();
            Out.bBoundsAdded = true;
        }
        else if (Volume)
        {
            World->EditorDestroyActor(Volume, true); // its brush was not made: no unlabelled volume is left behind
        }
    }
    if (Out.Bounds.IsEmpty())
    {
        Out.Why = TEXT("no NavMeshBoundsVolume covers the shell");
        if (!bApply) return Out;
    }
    // The level's nav mesh, made now when it has none, so the layers it needs are set before anything builds it.
    if (bApply && !TActorIterator<ARecastNavMesh>(World)) Nav->GetDefaultNavDataInstance(FNavigationSystem::Create);
    const auto Needed = [&Reach, &Cover](double Tile) { return FMath::Max(Reach.Layers, FMath::DivideAndRoundUp(Reach.LayerTiles, FMath::Max(1, GridCells(Cover, FMath::Max(1.0, Tile))))); };
    Out.Layers = Needed(GetDefault<ARecastNavMesh>()->TileSizeUU);
    bool bAny = false, bShort = false;
    for (TActorIterator<ARecastNavMesh> It(World); It; ++It)
    {
        ARecastNavMesh* Mesh = *It;
        bAny = true;
        const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("name"), Mesh->GetName());
        // Every tile layer the shell makes, over the cells budgeted for the bounds that cover it, and no fewer than its
        // tallest stack; a fixed pool must hold them all.
        const int32 Cells = FMath::Max(1, GridCells(Cover, FMath::Max(1.0f, Mesh->TileSizeUU)));
        const int32 Layers = Needed(Mesh->TileSizeUU);
        Out.Layers = FMath::Max(Out.Layers, Layers);
        const int32 Pool = FMath::Max(Reach.LayerTiles, Cells * Reach.Layers);
#if MCP_HAS_NAV_AVERAGE_LAYERS_PER_TILE
        const double Had = Mesh->bFixedTilePoolSize ? Mesh->TilePoolSize : Mesh->AverageLayersPerTile;
        const bool bFits = Had >= (Mesh->bFixedTilePoolSize ? Pool : Layers);
#else
        // No per-tile layer budget before 5.7: a pool that is not fixed takes the layers it is given.
        const double Had = Mesh->bFixedTilePoolSize ? Mesh->TilePoolSize : Layers;
        const bool bFits = !Mesh->bFixedTilePoolSize || Had >= Pool;
#endif
        const bool bMay = bApply && McpCapabilityPrincipal::ActiveRequestPermitsObject(Mesh); // one in another team's level is only read
        if (!bFits && bMay)
        {
            Mesh->Modify();
            if (Mesh->bFixedTilePoolSize) Mesh->TilePoolSize = Pool;
#if MCP_HAS_NAV_AVERAGE_LAYERS_PER_TILE
            else Mesh->AverageLayersPerTile = static_cast<float>(Layers);
#endif
            Row->SetNumberField(TEXT("raisedFrom"), Had);
            Mesh->MarkPackageDirty();
        }
        bShort |= !bFits && !bMay;
#if MCP_HAS_NAV_AVERAGE_LAYERS_PER_TILE
        Row->SetNumberField(TEXT("averageLayersPerTile"), Mesh->AverageLayersPerTile);
#endif
        if (Mesh->bFixedTilePoolSize) Row->SetNumberField(TEXT("tilePoolSize"), Mesh->TilePoolSize);
        Out.Meshes.Add(MakeShared<FJsonValueObject>(Row));
    }
    if (!bAny && Out.Why.IsEmpty()) Out.Why = TEXT("the level has no Recast nav mesh");
    if (bShort) Out.Why = FString::Printf(TEXT("the level's nav mesh holds fewer than the %d layers per tile the shell needs"), Out.Layers);
    Out.bHolds = Out.Why.IsEmpty() && bAny;
    return Out;
}
} // namespace McpFloorPlan
