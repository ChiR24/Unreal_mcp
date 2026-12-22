#pragma once

// The source model a static mesh read into plain data takes: the hi-res one a Nanite mesh may keep (5.1 on), else
// source LOD 0; before 5.1 a mesh kept only source LOD 0.
#include "CoreMinimal.h"
#include "Engine/StaticMesh.h"
#include "Runtime/Launch/Resources/Version.h"

#if WITH_EDITOR
/** The triangles of the source model a read takes, as the engine counted them when that model was last committed;
 *  MAX_uint32 when it kept no count (or the mesh has no source model). UE5.0's source model keeps no cached count,
 *  so the read reports MAX_uint32 there (FeatureDetection.json STATICMESH_SOURCE_TRIANGLE_COUNT). */
inline uint32 McpStaticMeshReadSourceTriangles(const UStaticMesh& Mesh)
{
#if MCP_HAS_STATICMESH_SOURCE_TRIANGLE_COUNT
#if MCP_HAS_STATICMESH_HIRES_SOURCE_MODEL
	if (Mesh.IsHiResMeshDescriptionValid()) return Mesh.GetHiResSourceModel().CacheMeshDescriptionTrianglesCount;
#endif
	return Mesh.GetNumSourceModels() > 0 ? Mesh.GetSourceModel(0).CacheMeshDescriptionTrianglesCount : MAX_uint32;
#else
	return MAX_uint32;
#endif
}
#endif
