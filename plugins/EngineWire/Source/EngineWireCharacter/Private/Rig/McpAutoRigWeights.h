// Copyright (c) 2025 EngineWire Contributors
#pragma once

// solve_weights' stages: the handles rasterized into the solid's cells (McpAutoRigHandles), the bounded biharmonic
// solve over them (McpAutoRigBiharmonic), and the cell weights carried to the surface (McpAutoRigSurfaceWeights).

#include "Rig/McpAutoRig.h"

namespace McpAutoRig
{
/** The solid's cells as the solve sees them: each cell's handle bone (none for a free cell), its free or fixed index,
 *  the bones that hold cells, and the cells kept (those of pieces a handle reaches). */
struct FHandleCells
{
	TArray<int32> Owner, FreeIndex, FixedIndex, HandleBones, Kept, KeptIndex;
	int32 NFree = 0, NFixed = 0;
};
bool PlaceHandles(const FSkeleton& Skeleton, const FWeightOptions& Options, const McpSpatial::FWindingNumber& Winding, const FSolidGrid& Grid, FHandleCells& Cells,
	FWeightResult& Out, FString& OutError, FString& OutCode);
/** One weight function per handle bone over the cells: min x'Qx with Q = L L, the handle's cells fixed, bounded to 0..1
 *  by ADMM over one factorization. */
bool SolveCellWeights(const FSolidGrid& Grid, const FHandleCells& Cells, const FWeightOptions& Options, TArray<TArray<float>>& CellWeight, FWeightResult& Out,
	FString& OutError, FString& OutCode);
/** The vertices' weights: trilinear over the cells each sees through the solid, mirrored where the mesh is symmetric, the
 *  strongest MaxInfluences kept. */
void SurfaceWeights(const FSurface& Surface, const FSkeleton& Skeleton, const FWeightOptions& Options, const McpSpatial::FWindingNumber& Winding, const FSolidGrid& Grid,
	const FHandleCells& Cells, const TArray<TArray<float>>& CellWeight, FWeightResult& Out);
} // namespace McpAutoRig
