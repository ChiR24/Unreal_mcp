// Copyright (c) 2025 EngineWire Contributors

#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectKey.h"

class AActor;

// A prop buried in another, measured on what the two draw rather than on how they collide.
// The collision checks see only what bodies touch, so a prop wholly inside a rock that collides by its own triangles
// (it touches none of them), or a prop inside a shell whose shapes do not push it, read as apart. Here the other
// actor's render triangles get a fast winding number tree (Barill et al. 2018) and the prop's surface is sampled by
// area: the share of samples the other mesh encloses is how buried it is. A sample counts as enclosed at winding number 0.75 or more, signed: about 1 inside an outward closed surface,
// at most a half beside an open kit panel (no back), and -1 inside a room modeled as inward faces, which encloses
// nothing. Trees and samples are kept per actor until its parts move or change.
namespace McpPlacement {
/** Share at or above which a prop counts as buried in another even when their collision says apart. */
inline constexpr double McpBuriedShareThreshold = 0.5;

/**
 * Share of Actor's surface inside Other's drawn geometry, 0 to 1; -1 when either has no mesh to measure. Measured only
 * when a quarter or more of SelfBox lies in OtherBox (a graze cannot bury half a surface); 0 otherwise.
 */
double McpBuriedShare(AActor *Actor, AActor *Other, const FBox &SelfBox, const FBox &OtherBox);

struct FMeasured;
using FMeasureCache = TMap<TObjectKey<AActor>, TSharedPtr<FMeasured>>;
/** The actor's tree and samples, kept until its parts change, Capacity triangles in all, or it is gone (game thread only).
 *  The caller's stays whole when a later measure drops it from Cache. Full geometry scripting only. */
TSharedPtr<const FMeasured> Measure(AActor *Actor, FMeasureCache &Cache, int64 Capacity);
} // namespace McpPlacement
