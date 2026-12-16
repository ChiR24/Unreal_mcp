#pragma once

// The embedded FAnimNode_Base struct an AnimGraph node keeps its runtime settings in (`Node` on most nodes, `BlendNode`
// on a Two Way Blend). UAnimGraphNode_Base::GetFNodeProperty names it, but it is protected through 5.3, so the property is
// found here the way that function finds it: the node class's first struct property whose struct derives from
// FAnimNode_Base.
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "AnimGraphNode_Base.h"
#include "UObject/UnrealType.h"

/** The node's FAnimNode_Base struct property; null for a node that has none. */
inline FStructProperty* McpAnimNodeProperty(const UAnimGraphNode_Base* Node)
{
	if (!Node)
	{
		return nullptr;
	}
	const UScriptStruct* AnimNodeStruct = FAnimNode_Base::StaticStruct();
	for (TFieldIterator<FStructProperty> It(Node->GetClass(), EFieldIteratorFlags::IncludeSuper); It; ++It)
	{
		if (It->Struct && It->Struct->IsChildOf(AnimNodeStruct))
		{
			return *It;
		}
	}
	return nullptr;
}
