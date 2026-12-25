#pragma once

#include "CoreMinimal.h"

class UObject;
class UStaticMesh;
struct FMeshDescription;

// A static mesh's source geometry, read and let go of again. What UStaticMesh::GetMeshDescription loads stays in memory
// until somebody clears it, about half a kilobyte a triangle, and so does what a Nanite build reads (UE 5.7 on); the
// engine clears it only after it loaded or imported the mesh itself. In an evening of imports and of checks of
// Blueprints' parts that came to several gigabytes. So a call reads a source through here, and a mesh it saved counts as
// read: the last million triangles stay loaded, since the next call often reads them again, and what is older goes
// between two calls, when no handler holds a pointer into it. (The stored copy of an asset made in this session is the
// engine's to keep: FEditorBulkData lets go of it only once the package is loaded anew.)
namespace McpHandlerUtils
{
// LOD 0 of Mesh's source, good until the call ends; null without a mesh or a source.
ENGINEWIRE_API const FMeshDescription* MeshSource(const UStaticMesh* Mesh);

// Object's source may have been loaded another way (a copy into a dynamic mesh, the build a save waited for). Nothing for
// what is no static mesh.
ENGINEWIRE_API void NoteMeshSource(const UObject* Object);

// Lets go of the noted sources older than the last KeptTriangles. The subsystem's tick asks between calls, a script between
// its steps, and a handler that goes through many meshes between two of them, holding no pointer into any.
void TrimMeshSources(int64 KeptTriangles = 1000000);

// Lets go of whole meshes: those noted that are saved and that nothing uses, as Content Browser > Unload does; each is read
// from its file again when something asks for it. One in the level, open in an editor or with unsaved changes stays. An
// editor keeps about 400 bytes for each triangle imported in it until it closes: 90 million of them took it past what the
// machine has. Asked where no handler holds a mesh (an import, before it begins), it collects garbage only once the editor
// has grown by Grown bytes since it did last. The undo history holds each mesh a step of it changed: where the editor still
// holds more than Much bytes, and that history one of them, it goes too (true then).
bool UnloadIdleMeshes(uint64 Grown = 1024ull * 1024 * 1024, uint64 Much = MAX_uint64);
} // namespace McpHandlerUtils
