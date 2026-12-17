#pragma once

// The source model a static mesh read into plain data takes: the hi-res one a Nanite mesh may keep (5.1 on), else
// source LOD 0; before 5.1 a mesh kept only source LOD 0.
#include "CoreMinimal.h"
#include "Engine/StaticMesh.h"
#include "Runtime/Launch/Resources/Version.h"

#if WITH_EDITOR
/** The triangles of the source model a read takes, as the engine counted them when that model was last committed;
 *  MAX_uint32 when it kept no count (or the mesh has no source model). */
inline uint32 McpStaticMeshReadSourceTriangles(const UStaticMesh& Mesh)
{
#if ENGINE_MAJOR_VERSION > 5 || ENGINE_MINOR_VERSION >= 1
	if (Mesh.IsHiResMeshDescriptionValid()) return Mesh.GetHiResSourceModel().CacheMeshDescriptionTrianglesCount;
#endif
	return Mesh.GetNumSourceModels() > 0 ? Mesh.GetSourceModel(0).CacheMeshDescriptionTrianglesCount : MAX_uint32;
}
#endif
