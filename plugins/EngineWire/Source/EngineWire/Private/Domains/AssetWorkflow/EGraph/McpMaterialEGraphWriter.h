// Copyright (c) 2025 EngineWire Contributors
//
// Writing an extracted choice back to a Material's graph IR (McpMaterialEGraph.h: Write).

#pragma once

#include "CoreMinimal.h"
#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraph.h"

namespace McpMaterialEGraph
{
struct FExpressionSpec
{
	FString Class;
	// Input index of each child (or INDEX_NONE: the child sets a prop, or is the key/name symbol).
	TArray<int32> InputOf;
	// Prop that takes a constant child instead of a wire, per child (empty: must be wired).
	TArray<FString> ConstPropOf;
	TMap<FString, FString> Props;
};

FString FloatText(double Value);
/** The expression class, child inputs and settings that make Node; false for an operator no expression computes. */
bool SpecFor(const FMcpEGraph& Graph, const FMcpENode& Node, FExpressionSpec& Out);

struct FWriter
{
	const FMcpIrGraph& IrGraph;
	const FMcpEGraph& Graph;
	const McpIrEGraph::FLowering& Lowering;
	const FMcpExtraction& Extraction;
	const FWriteOptions& Options;
	TArray<FMcpIrOp>& Ops;
	McpIrEGraph::FWriteStats& Stats;
	FString Error;

	// Ops by phase, joined in order at the end (adds, settings, unwires, wires, removals).
	TArray<FMcpIrOp> Adds, Sets, Unwires, Wires, Removes;
	// Class -> (node id or caller id, output pin) computing it.
	TMap<FMcpEClassId, TPair<FString, FString>> Made;
	TSet<FString> Used;
	// Classes whose per-vertex value is being emitted (their interpolator comes after).
	TSet<FMcpEClassId> Interpolating;
	TMap<FString, const FMcpIrNode*> Nodes;
	// (node, input pin) -> (from node, from pin) as it is now.
	TMap<TPair<FString, FString>, TPair<FString, FString>> Current;
	int32 Fresh = 0;
	FVector2D Anchor = FVector2D::ZeroVector;

	static TArray<const FMcpIrPin*> Pins(const FMcpIrNode& Node, bool bOutput);

	FString OutputPin(const FString& NodeId, int32 Output) const;

	FString InputPin(const FString& NodeId, int32 Index, const FString& NewClassFallback) const;

	// Input pin names of a class the writer makes (the names UMaterialExpression::GetInputName gives them).
	static FString NewInputName(const FString& Class, int32 Index);

	void Wire(const TPair<FString, FString>& From, const FString& ToNode, const FString& ToPin);

	void Unwire(const FString& ToNode, const FString& ToPin);

	void SetProp(const FString& Node, const FString& Prop, const FString& Value);

	// A kept expression of this class that once computed this e-class with this operator, not yet claimed.
	const McpIrEGraph::FOrigin* Reusable(FMcpEClassId Class, FName Op, const FString& ExpressionClass) const;

	const FMcpENode* Chosen(FMcpEClassId Class) const;

	TPair<FString, FString> Emit(FMcpEClassId ClassIn, int32 Depth);

	bool Run(TArray<FMcpIrOp>& Out);
};
} // namespace McpMaterialEGraph
