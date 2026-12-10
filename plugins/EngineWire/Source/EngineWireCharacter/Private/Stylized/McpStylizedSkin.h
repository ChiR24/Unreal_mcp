// Copyright (c) 2025 EngineWire Contributors
#pragma once

// The stylized rig's CPU skin: a mesh's source surface posed by linear blend skinning, for the proofs of
// compile_squash_stretch and verify_stylized_rom.

#include "Stylized/McpStylized.h"
#include "Rig/McpAutoRigActions.h"

namespace McpStylized
{
/** T's surface (or Rest, its positions with morph targets applied, when given) skinned in Comp: each vertex the
 *  weighted sum of its bones' full transforms (scale included) applied to it from their reference pose. */
TArray<FVector3d> SkinSurface(const McpAutoRig::FTarget& T, const TArray<TArray<McpAutoRig::FInfluence>>& W, const TArray<FTransform>& Comp, const TArray<FVector3d>* Rest = nullptr);
/** One vertex at Rest skinned in Comp by its influences W, as SkinSurface skins each. */
FVector3d SkinVertex(const McpAutoRig::FTarget& T, const TArray<McpAutoRig::FInfluence>& W, const TArray<FTransform>& Comp, const FVector3d& Rest);
/** The signed volume of Region (triangles of T's surface) skinned in Comp, about O: an open patch, so the cone from O. */
double RegionVolume(const McpAutoRig::FTarget& T, const TArray<TArray<McpAutoRig::FInfluence>>& W, const TArray<FTransform>& Comp, const TArray<int32>& Region, const FVector3d& O);
/** The cross-section exponent Thin of StretchPose that holds a chain's region at its volume when stretched by S: the
 *  rigid 1/2 where Change (the region's relative volume change in a stretched pose) is already within 1e-4, else the
 *  root of Change over Thin in [0, 3] by bisection, or the end nearest it when the skin cannot reach it (a region its
 *  chain's bones barely hold). */
double HoldVolume(const TArray<int32>& Parents, const FChain& Chain, double S, const FVector3d& Axis, const TArray<FTransform>& Local, const TArray<FTransform>& Comp, TFunctionRef<double(const TArray<FTransform>&)> Change);
} // namespace McpStylized
