#pragma once

// Adding and removing a blend space's samples. Where the engine has UBlendSpaceController (5.9 on), the controller does
// both, checking each new sample the way the editor does; before it UBlendSpace's own AddSample and DeleteSample did
// (deprecated from 5.9). Neither opens an undo step here: the callers make their own.
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Animation/BlendSpace.h"
#if MCP_HAS_BLEND_SPACE_CONTROLLER
#include "BlendSpaceController.h"
#endif

/** Adds a sample playing Animation at Value; INDEX_NONE when the blend space refuses it. */
inline int32 McpAddBlendSample(UBlendSpace* BlendSpace, UAnimSequence* Animation, const FVector& Value)
{
#if MCP_HAS_BLEND_SPACE_CONTROLLER
	UBlendSpaceController* Controller = UBlendSpaceController::Get(BlendSpace);
	return Controller ? Controller->AddAnimationSample(Animation, Value, false) : INDEX_NONE;
#else
	return BlendSpace->AddSample(Animation, Value);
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
