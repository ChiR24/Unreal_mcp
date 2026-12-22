// Copyright (c) 2025 EngineWire Contributors
//
// The level's nav mesh rebuilt on finer cells, for a caller that found its layout holds only on them (compile_interior
// navCells "fit"): written as configure_nav_mesh_settings cellSize writes it, inside the caller's undo step, and refused as
// it refuses a nav mesh in a level outside the caller's paths.
#include "Domains/Navigation/McpNavProbe.h"
#include "Domains/Navigation/McpNavPrivate.h"
#include "Foundation/McpCapabilityPrincipal.h"

namespace McpNavProbe
{
bool SetLevelCells(UWorld* World, double CellCm, FString& OutWhy)
{
    UNavigationSystemV1* NavSys = World ? FNavigationSystem::GetCurrent<UNavigationSystemV1>(World) : nullptr;
    ARecastNavMesh* NavMesh = NavSys ? Cast<ARecastNavMesh>(NavSys->GetDefaultNavDataInstance()) : nullptr;
    if (!NavMesh)
    {
        OutWhy = !World ? TEXT("no editor world") : !NavSys ? TEXT("no navigation system") : TEXT("the level has no Recast nav mesh");
        return false;
    }
    if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(NavMesh))
    {
        OutWhy = FString::Printf(TEXT("%s is in a level outside this caller's paths"), *NavMesh->GetActorLabel());
        return false;
    }
    NavMesh->Modify();
    PRAGMA_DISABLE_DEPRECATION_WARNINGS
    McpNavigationHandlers::McpNavMeshResolution(NavMesh).CellSize = static_cast<float>(CellCm);
    PRAGMA_ENABLE_DEPRECATION_WARNINGS
    // As the editor does on its own edit of a generation property: the cells matched to the tile, the config refilled,
    // and the mesh rebuilt when navigation auto-updates.
    FPropertyChangedEvent Changed(ARecastNavMesh::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(ARecastNavMesh, TileSizeUU)), EPropertyChangeType::ValueSet);
    NavMesh->PostEditChangeProperty(Changed);
    NavMesh->MarkPackageDirty();
    return true;
}
} // namespace McpNavProbe
