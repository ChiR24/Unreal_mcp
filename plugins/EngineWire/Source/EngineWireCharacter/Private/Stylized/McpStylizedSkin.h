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
} // namespace McpStylized
