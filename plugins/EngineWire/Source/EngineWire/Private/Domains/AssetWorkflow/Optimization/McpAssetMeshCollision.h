#pragma once

#include "PhysicsEngine/AggregateGeom.h"
#include "UObject/StrongObjectPtr.h"

class UStaticMesh;

namespace McpMeshCollision
{
/** Builds the physics of Mesh from the shapes its body setup holds now, and of its placed copies, which keep their old bodies
 *  until then. How many copies. */
int32 Refresh(UStaticMesh& Mesh);

/**
 * Around an import over Asset. The engine's importer adds the file's collision to the shapes a mesh has, and a hull of its own
 * to a box: the old shape stayed around the new model, unseen. While one of these lives the mesh has none; at its end it has the
 * file's own, or the ones it had where the file brought none. Nothing for any other asset.
 */
struct FBeforeImport
{
    explicit FBeforeImport(UObject* Asset);
    ~FBeforeImport();

private:
    TStrongObjectPtr<UStaticMesh> Mesh;
    FKAggregateGeom Old;
};
} // namespace McpMeshCollision
