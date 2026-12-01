// Copyright (c) 2025 EngineWire Contributors
//
// The subset of the material rules the shader compiler applies on its own: the baseline a rewrite is measured from.

#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraph.h"

namespace McpMaterialEGraph
{
TArray<FMcpRewrite> CompilerRules()
{
	// What the shader compilers measured here already do to a material's HLSL (checked on SF_VULKAN_SM5 against
	// compiled instruction counts): fold constants and common subexpressions, drop identities and self-cancelling
	// terms, merge swizzles, divide by a constant as a multiply. Not reassociation or distribution (operand order is
	// kept), nor anything that needs a value's range.
	static const TSet<FString> Kept = {TEXT("commute-add"), TEXT("commute-mul"), TEXT("commute-min"), TEXT("commute-max"), TEXT("commute-dot"),
		TEXT("add-0"), TEXT("sub-0"), TEXT("mul-1"), TEXT("div-1"), TEXT("pow-1"), TEXT("one-minus"), TEXT("one-minus-rev"), TEXT("one-minus-twice"),
		TEXT("min-self"), TEXT("max-self"), TEXT("sat-twice"), TEXT("abs-twice"), TEXT("clamp-01-is-sat"), TEXT("clamp-01-is-sat-rev"),
		TEXT("lerp-same"), TEXT("lerp-0"), TEXT("lerp-1"), TEXT("switch-same"), TEXT("mask-all"), TEXT("mask-mask"), TEXT("mask-append"),
		TEXT("append-masks"), TEXT("add-sub-cancel"), TEXT("sub-add-cancel"), TEXT("mul-0"), TEXT("sub-self"), TEXT("div-self"), TEXT("div-by-constant")};
	TArray<FMcpRewrite> Out = Rules();
	Out.RemoveAll([](const FMcpRewrite& Rule) { return !Kept.Contains(Rule.Name()); });
	return Out;
}
} // namespace McpMaterialEGraph
