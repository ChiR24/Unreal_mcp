// Copyright (c) 2025 EngineWire Contributors
//
// The material writer's pin and op bookkeeping: pin names, wiring, settings, and reusing expressions that already
// compute a class.

#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraph.h"

#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraphOps.h"
#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraphWriter.h"

namespace McpMaterialEGraph
{
TArray<const FMcpIrPin*> FWriter::Pins(const FMcpIrNode& Node, bool bOutput)
{
	TArray<const FMcpIrPin*> Found;
	for (const FMcpIrPin& Pin : Node.Pins)
	{
		if (Pin.bOutput == bOutput)
		{
			Found.Add(&Pin);
		}
	}
	return Found;
}

FString FWriter::OutputPin(const FString& NodeId, int32 Output) const
{
	const FMcpIrNode* const* Found = Nodes.Find(NodeId);
	if (!Found)
	{
		return FString();
	}
	const TArray<const FMcpIrPin*> Outputs = Pins(**Found, true);
	return Outputs.IsValidIndex(Output) ? Outputs[Output]->Name : FString();
}

FString FWriter::InputPin(const FString& NodeId, int32 Index, const FString& NewClassFallback) const
{
	const FMcpIrNode* const* Found = Nodes.Find(NodeId);
	if (Found)
	{
		const TArray<const FMcpIrPin*> Inputs = Pins(**Found, false);
		return Inputs.IsValidIndex(Index) ? Inputs[Index]->Name : FString();
	}
	return NewClassFallback;
}

FString FWriter::NewInputName(const FString& Class, int32 Index)
{
	if (Class == TEXT("MaterialExpressionLinearInterpolate"))
	{
		return Index == 0 ? TEXT("A") : Index == 1 ? TEXT("B") : TEXT("Alpha");
	}
	if (Class == TEXT("MaterialExpressionClamp"))
	{
		return Index == 0 ? TEXT("") : Index == 1 ? TEXT("Min") : TEXT("Max");
	}
	if (Class == TEXT("MaterialExpressionPower"))
	{
		return Index == 0 ? TEXT("Base") : TEXT("Exp");
	}
	if (Class == TEXT("MaterialExpressionAdd") || Class == TEXT("MaterialExpressionSubtract") || Class == TEXT("MaterialExpressionMultiply") ||
		Class == TEXT("MaterialExpressionDivide") || Class == TEXT("MaterialExpressionMin") || Class == TEXT("MaterialExpressionMax") ||
		Class == TEXT("MaterialExpressionDotProduct") || Class == TEXT("MaterialExpressionAppendVector"))
	{
		return Index == 0 ? TEXT("A") : TEXT("B");
	}
	if (Class == TEXT("MaterialExpressionNormalize"))
	{
		return TEXT("VectorInput");
	}
	return FString();
}

void FWriter::Wire(const TPair<FString, FString>& From, const FString& ToNode, const FString& ToPin)
{
	const TPair<FString, FString>* Now = Current.Find({ToNode, ToPin});
	if (Now && *Now == From)
	{
		return;
	}
	FMcpIrOp Op;
	Op.Op = EMcpIrOp::Connect;
	Op.Graph = IrGraph.Name;
	Op.Node = From.Key;
	Op.Pin = From.Value;
	Op.ToNode = ToNode;
	Op.ToPin = ToPin;
	Wires.Add(MoveTemp(Op));
	++Stats.Rewired;
}

void FWriter::Unwire(const FString& ToNode, const FString& ToPin)
{
	const TPair<FString, FString>* Now = Current.Find({ToNode, ToPin});
	if (!Now)
	{
		return;
	}
	FMcpIrOp Op;
	Op.Op = EMcpIrOp::Disconnect;
	Op.Graph = IrGraph.Name;
	Op.Node = Now->Key;
	Op.Pin = Now->Value;
	Op.ToNode = ToNode;
	Op.ToPin = ToPin;
	Unwires.Add(MoveTemp(Op));
}

void FWriter::SetProp(const FString& Node, const FString& Prop, const FString& Value)
{
	if (const FMcpIrNode* const* Found = Nodes.Find(Node))
	{
		const FString* Now = (*Found)->Props.Find(Prop);
		if (Now && *Now == Value)
		{
			return;
		}
	}
	FMcpIrOp Op;
	Op.Op = EMcpIrOp::SetProp;
	Op.Graph = IrGraph.Name;
	Op.Node = Node;
	Op.Pin = Prop;
	Op.Value = Value;
	Sets.Add(MoveTemp(Op));
}

const McpIrEGraph::FOrigin* FWriter::Reusable(FMcpEClassId Class, FName Op, const FString& ExpressionClass) const
{
	for (const TPair<FMcpEClassId, McpIrEGraph::FOrigin>& Item : Lowering.Origins)
	{
		if (Item.Value.Op == Op && Graph.Find(Item.Key) == Class && !Used.Contains(Item.Value.Node) && Nodes.Contains(Item.Value.Node) &&
			ClassOf(Nodes[Item.Value.Node]->Kind) == ExpressionClass)
		{
			return &Item.Value;
		}
	}
	return nullptr;
}

const FMcpENode* FWriter::Chosen(FMcpEClassId Class) const
{
	return Extraction.Choice.Find(Graph.Find(Class));
}
} // namespace McpMaterialEGraph
