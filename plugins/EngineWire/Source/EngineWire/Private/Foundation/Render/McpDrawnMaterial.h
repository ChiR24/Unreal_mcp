// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

class UMaterialInterface;

// Why a mesh slot draws the engine's default grid material in place of the one it names (Foundation/Render). Read from
// the engine's own fallbacks (5.8 StaticMeshSceneProxy, UMaterial::SetMaterialUsage, FMaterialRenderProxy::
// GetMaterialWithFallback): no material; one made from the grid itself; a material whose domain a mesh cannot draw
// (user interface, post process, light function: only surface, decal and volume materials take a mesh usage, and the
// mesh's usage check fails for the rest); and one whose shaders failed to compile, whose render proxy never completes
// and falls back to the grid. The reading is here; the judgment is content.dl's.
namespace McpDrawnMaterial
{
/** What decides whether Material, set on a mesh slot, draws itself: whether there is one, whether it is made from the
 *  engine's grid, its domain, and how its shaders compiled. Judged by audit_placement's content rule set
 *  (Resources/Rules/content.dl): no_material, grid_material, wrong_domain, compile_failed. */
struct FDrawn
{
    bool bNone = false;     // no material, or one with no base material
    bool bGridBase = false; // made from the engine's default surface material
    FString Domain;         // the base material's domain as its enum names it (MD_Surface, MD_UI, ...)
    bool bCompiled = false; // a resource whose compilation finished; a material still compiling is not judged
    int32 Errors = 0;
    bool bShaderMap = false;
};

/** Reads Material as a slot draws it. Nothing is compiled. */
FDrawn Read(const UMaterialInterface* Material);

/** The sentence for a slot drawing the grid for Cause (one of the four above), naming Material and the fix. */
FString GridSentence(const FString& Cause, const UMaterialInterface* Material);
} // namespace McpDrawnMaterial
