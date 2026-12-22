// Copyright (c) 2025 EngineWire Contributors
//
// How the spatial core keeps bad input out and its C++ exceptions in (McpSpatialCore.cpp, McpSpatialRepair.cpp,
// McpSpatialWinding.cpp, and their tests). The core indexes meshes without checks, so every function of McpSpatialCore.h first refuses a mesh that
// breaks FMesh's rules. Manifold and the core report a failed allocation, among other failures, by throwing; every
// function of McpSpatialCore.h catches what is thrown and reports it as an error, so nothing unwinds into a module
// built without exceptions.

#pragma once

#include "CoreMinimal.h"
#include "McpSpatialCore.h"

#include <cstddef>
#include <functional>

namespace McpSpatial::Guard
{
/**
 * What makes Mesh unsound as FMesh defines it, or empty when nothing does: whole triangles whose indices name positions,
 * and with bAttributes the corner attributes (NumCornerProps for each of the 3 corners of every triangle), the groups
 * (none, or one per triangle) and a normal that lies within the corner attributes.
 */
FString MeshProblem(const FMesh& Mesh, bool bAttributes);

/** Called inside a catch (...): the exception being handled as an error code (OUT_OF_MEMORY or EXCEPTION) and text. */
void DescribeCurrentException(FString& OutErrorCode, FString& OutError);

/**
 * Body(0) .. Body(N - 1) on the engine's task threads, in batches of 64. An exception a batch throws would unwind through
 * the engine's task system: the first one is kept, the batches not yet started are skipped, and it is rethrown on the
 * calling thread once ParallelFor returns, where the caller's catch reports it.
 */
void ParallelFor(size_t N, const std::function<void(size_t)>& Body);
} // namespace McpSpatial::Guard
