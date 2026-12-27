#pragma once

// Adding and removing a blend space's samples. Where the engine has UBlendSpaceController (5.9 on), the controller does
// both, checking each new sample the way the editor does; before it UBlendSpace's own AddSample and DeleteSample did
// (deprecated from 5.9). Neither opens an undo step here: the callers make their own.
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Animation/BlendSpace.h"
#include "Animation/BlendSpace1D.h"
#if MCP_HAS_BLEND_SPACE_CONTROLLER
#include "BlendSpaceController.h"
#endif

/** Where a sample asked for at Value goes, as the asset's own editor places one: on the grid of an axis that snaps to it, and at
 *  0 on an axis the blend space does not show. */
inline FVector McpBlendSamplePlace(const UBlendSpace& BlendSpace, const FVector& Value)
{
	FVector Place = FVector::ZeroVector;
	for (int32 Axis = 0; Axis < (BlendSpace.IsA<UBlendSpace1D>() ? 1 : 2); ++Axis)
	{
		const FBlendParameter& Parameter = BlendSpace.GetBlendParameter(Axis);
		const double Step = Parameter.GetGridSize();
#if MCP_HAS_BLEND_SPACE_CONTROLLER
		const bool bSnaps = Parameter.bSnapToGrid || BlendSpace.bInterpolateUsingGrid; // the controller takes no other place on either
#else
		const bool bSnaps = Parameter.bSnapToGrid;
#endif
		// An axis ends at a float: what lies a rounding error beyond it lies outside.
		Place[Axis] = static_cast<float>(bSnaps && Step > 0.0 ? Parameter.Min + Step * FMath::RoundToDouble((Value[Axis] - Parameter.Min) / Step) : Value[Axis]);
	}
	return Place;
}

/** Adds a sample playing Animation at Value (McpBlendSamplePlace), widening an axis it lies beyond; INDEX_NONE when the blend
 *  space refuses it. */
inline int32 McpAddBlendSample(UBlendSpace* BlendSpace, UAnimSequence* Animation, const FVector& Value)
{
	const FVector Place = McpBlendSamplePlace(*BlendSpace, Value);
#if MCP_HAS_BLEND_SPACE_CONTROLLER
	UBlendSpaceController* Controller = UBlendSpaceController::Get(BlendSpace);
	if (!Controller)
	{
		return INDEX_NONE;
	}
	BlendSpace->ExpandRangeForSample(Place); // AddSample did it itself; the controller refuses what lies beyond an axis
	return Controller->AddAnimationSample(Animation, Place, false);
#else
	return BlendSpace->AddSample(Animation, Place);
#endif
}

/** Removes the sample at Index; false when there is none. Samples after it may move (remove from the last one down). */
inline bool McpRemoveBlendSample(UBlendSpace* BlendSpace, int32 Index)
{
#if MCP_HAS_BLEND_SPACE_CONTROLLER
	UBlendSpaceController* Controller = UBlendSpaceController::Get(BlendSpace);
	return Controller && Controller->RemoveSample(Index, false);
#else
	return BlendSpace->DeleteSample(Index);
#endif
}
