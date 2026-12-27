#pragma once

#include "PhysicsEngine/AggregateGeom.h"
#include "UObject/StrongObjectPtr.h"

class UStaticMesh;

namespace McpMeshCollision
{
/** Builds the physics of Mesh from the shapes its body setup holds now, and of its placed copies, which keep their old bodies
 *  until then. How many copies. */
int32 Refresh(UStaticMesh& Mesh);

/** box, sphere, capsule, complex or none, in lower case. */
bool IsType(const FString& Type);

/** How many of Mesh's shapes came with its file or were given to it: not a hull an importer fitted itself. */
int32 GivenShapes(const UStaticMesh& Mesh);

/** Gives Mesh that collision in place of what it has, unsaved, and refreshes its placed copies. How many copies; INDEX_NONE where it
 *  has no body setup and none can be made. */
int32 Set(UStaticMesh& Mesh, const FString& Type);

/**
 * Around an import over Asset. The engine's importer adds the file's collision to the shapes a mesh has, and a hull of its own
 * to a box: the old shape stayed around the new model, unseen. While one of these lives the mesh has none; at its end it has the
 * file's own, or what it had where the file brought none: scenery freed of its collision got a hull again at every import.
 * Nothing for any other asset.
 */
struct FBeforeImport
{
    explicit FBeforeImport(UObject* Asset);
    ~FBeforeImport();

    /** For a caller that sets the collision of what came in: with the mesh among Made, the object paths the import made, it keeps what the
     *  importer gave it. An import that made nothing of it leaves it its own. */
    void LeaveTo(const TArray<FString>& Made);

private:
    TStrongObjectPtr<UStaticMesh> Mesh;
    FKAggregateGeom Old;
    bool bGivesBack = false;
};
} // namespace McpMeshCollision
