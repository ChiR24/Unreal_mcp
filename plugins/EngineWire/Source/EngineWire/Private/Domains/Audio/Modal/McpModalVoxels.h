// Copyright (c) 2025 EngineWire Contributors

#if MCP_HAS_EIGEN_HEADERS
#pragma once

#include "CoreMinimal.h"
#include "Domains/Audio/Modal/McpModalFem.h"

class UStaticMesh;

// A static mesh as solid voxels for the modal solver: its source mesh (not the render data, whose Nanite fallback is
// coarse) with the given scale, inside where the generalized winding number (Jacobson, Kavan and Sorkine-Hornung 2013;
// fast evaluation by Barill et al. 2018) is a half or more, so a mesh with small holes or self-intersections still has
// an inside; each voxel keeps the share of 27 points in it that are inside (the finite cell method's fill). The voxel
// edge is sized so the solid count comes near the budget, snapped so the bounds' thinnest side is a whole number of
// voxels, and only the largest face-connected body is kept: pieces that touch it along an edge or a corner would be
// hinges, and loose pieces would add rigid modes of their own. Bounds that would hold more than two million voxels at
// the snapped edge (a mesh thin for its size) are refused before any is filled.
namespace McpModalVoxels
{
struct FShape
{
    McpModalFem::FVoxels Voxels;
    FBox Bounds = FBox(ForceInit); // of the scaled mesh, cm
    int32 Triangles = 0;
    int32 Dropped = 0;              // solid voxels outside the largest body
};

/** A mesh read for its voxels: its triangles at one scale, and the trees the inside tests ask. */
struct FSource;

/** Reads the mesh, on the game thread; null with OutError when it has no triangles. The voxels ask only what this returns, so
 *  they, and the solves between them, may run on a worker. */
TSharedPtr<const FSource, ESPMode::ThreadSafe> Read(UStaticMesh* Mesh, const FVector& Scale, FString& OutError);

bool Voxelize(const FSource& Source, int32 Budget, FShape& Out, FString& OutError);

/** The same mesh at about a given voxel edge (cm, snapped the same way), for the discretization check. */
bool VoxelizeAt(const FSource& Source, double EdgeCm, FShape& Out, FString& OutError);

/** Read and voxelized at once. */
inline bool Voxelize(UStaticMesh* Mesh, const FVector& Scale, int32 Budget, FShape& Out, FString& OutError)
{
    const TSharedPtr<const FSource, ESPMode::ThreadSafe> Source = Read(Mesh, Scale, OutError);
    return Source && Voxelize(*Source, Budget, Out, OutError);
}
} // namespace McpModalVoxels

#endif
