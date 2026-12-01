// Copyright (c) 2025 EngineWire Contributors
//
// Lowering a Material's graph IR to e-graph terms (McpMaterialEGraph.h: Lower): the walker over the Expressions graph.

#pragma once

#include "CoreMinimal.h"
#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraph.h"

namespace McpMaterialEGraph
{
struct FLowerer
{
	const FMcpIrGraph& IrGraph;
	const FWidthOf& WidthOf;
	FMcpEGraph& Graph;
	McpIrEGraph::FLowering& Out;
	FLowerOptions Options;
	TMap<FString, const FMcpIrNode*> Nodes;
	// (node, input pin) -> (from node, from pin)
	TMap<TPair<FString, FString>, TPair<FString, FString>> Wires;
	TMap<FString, FMcpEClassId> Memo;
	TSet<FString> Visiting;
	FString Error;

	static TArray<const FMcpIrPin*> Pins(const FMcpIrNode& Node, bool bOutput);

	static int32 OutputIndex(const FMcpIrNode& Node, const FString& Pin);

	static double Prop(const FMcpIrNode& Node, const TCHAR* Name, double Default);

	static bool BoolProp(const FMcpIrNode& Node, const TCHAR* Name);

	// FLinearColor export text "(R=0.4,G=0.3,B=0.2,A=1.0)".
	static TArray<double> Color(const FMcpIrNode& Node, const TCHAR* Name);

	// The class an input reads: its wire, else the expression's own constant for it, else None.
	FMcpEClassId Input(const FMcpIrNode& Node, int32 Index, const TCHAR* ConstProp, double ConstDefault);

	bool IsWired(const FMcpIrNode& Node, int32 Index) const;

	FMcpEClassId Math(const FMcpIrNode& Node, FName Op, TConstArrayView<FMcpEClassId> Children);

	FMcpEClassId Opaque(const FMcpIrNode& Node, int32 OutputIndex);

	FMcpEClassId Lower(const FMcpIrNode& Node, int32 OutputIndex);

	FMcpEClassId Output(const FString& NodeId, const FString& Pin);
};
} // namespace McpMaterialEGraph
