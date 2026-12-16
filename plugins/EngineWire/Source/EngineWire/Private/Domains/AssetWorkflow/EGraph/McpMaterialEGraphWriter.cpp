// Copyright (c) 2025 EngineWire Contributors
//
// Writing an extracted choice back to a Material's graph IR: each chosen node is an expression kept, or made, and
// wired; expressions no longer used are removed, parameters kept when asked.

#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraphWriter.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraph.h"
#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraphOps.h"

namespace McpMaterialEGraph
{
TPair<FString, FString> FWriter::Emit(FMcpEClassId ClassIn, int32 Depth)
{
	const FMcpEClassId Class = Graph.Find(ClassIn);
	if (const TPair<FString, FString>* Known = Made.Find(Class))
	{
		return *Known;
	}
	const FMcpENode* Node = Chosen(Class);
	if (!Node)
	{
		Error = FString::Printf(TEXT("the extraction has no choice for e%d"), Class);
		return {};
	}
	// Computed per vertex, read per pixel: the value as chosen, then a Vertex Interpolator every reader takes it from.
	if (Options.Interpolate.Contains(Class) && !Interpolating.Contains(Class))
	{
		Interpolating.Add(Class);
		const TPair<FString, FString> PerVertex = Emit(Class, Depth + 1);
		if (!Error.IsEmpty())
		{
			return {};
		}
		FMcpIrOp NewNode;
		NewNode.Op = EMcpIrOp::AddNode;
		NewNode.Graph = IrGraph.Name;
		NewNode.Node = FString::Printf(TEXT("egraph%d"), Fresh++);
		NewNode.Kind = TEXT("MaterialExpressionVertexInterpolator");
		NewNode.Position = Anchor - FVector2D(260.0 * (Depth + 1), -120.0 * (Fresh % 8));
		const TPair<FString, FString> Result(NewNode.Node, FString());
		Adds.Add(MoveTemp(NewNode));
		++Stats.Added;
		Used.Add(Result.Key);
		Wire(PerVertex, Result.Key, FString());
		Made.Add(Class, Result);
		return Result;
	}
	// An opaque expression: always the one that owns its key; its inputs get what the choice computes.
	if (IsOpaqueOp(Node->Op))
	{
		const FName Key(*Letters(Graph, Node->Children[0]));
		const McpIrEGraph::FOrigin* Owner = OpaqueOwner(Lowering, Graph, Key, Class);
		if (!Owner)
		{
			Error = FString::Printf(TEXT("no expression owns the opaque value %s"), *Key.ToString());
			return {};
		}
		const TPair<FString, FString> Result(Owner->Node, OutputPin(Owner->Node, Owner->Output));
		Made.Add(Class, Result);
		if (!Used.Contains(Owner->Node))
		{
			Used.Add(Owner->Node);
			++Stats.Kept;
			for (int32 Index = 1; Index < Node->Children.Num(); ++Index)
			{
				const FString Pin = InputPin(Owner->Node, Index - 1, FString());
				const FMcpENode* Child = Chosen(Node->Children[Index]);
				if (Child && Child->Op == None)
				{
					Unwire(Owner->Node, Pin);
				}
				else
				{
					Wire(Emit(Node->Children[Index], Depth + 1), Owner->Node, Pin);
				}
			}
		}
		return Result;
	}
	// A Sine or Cosine of (Mul x k), k > 0, is the expression with Period 2 pi / k over x.
	FMcpENode Local = *Node;
	FString PeriodText;
	if ((Local.Op == Sin || Local.Op == Cos) && Local.Children.Num() == 1)
	{
		const FMcpENode* Inner = Chosen(Local.Children[0]);
		if (Inner && Inner->Op == Mul)
		{
			const FMcpEClassData& K = Graph.Data(Inner->Children[1]);
			if (K.bConst && K.Const.Num() == 1 && K.Const[0] > 0.0)
			{
				PeriodText = FloatText(2.0 * UE_DOUBLE_PI / K.Const[0]);
				Local.Children[0] = Inner->Children[0];
			}
		}
	}
	FExpressionSpec Spec;
	if (!SpecFor(Graph, Local, Spec))
	{
		Error = FString::Printf(TEXT("no expression computes %s"), *Local.Op.ToString());
		return {};
	}
	if (!PeriodText.IsEmpty())
	{
		Spec.Props.Add(TEXT("Period"), PeriodText);
	}
	// Keep an expression of the same kind that computed this class before, else make one.
	FString Id;
	const McpIrEGraph::FOrigin* Keep = Reusable(Class, Node->Op, Spec.Class);
	if (Keep)
	{
		Id = Keep->Node;
		++Stats.Kept;
	}
	else if (Local.Op == SSwitch)
	{
		Error = TEXT("a static switch parameter is never made anew: no switch of this class is left to keep");
		return {};
	}
	else
	{
		Id = FString::Printf(TEXT("egraph%d"), Fresh++);
		FMcpIrOp NewNode;
		NewNode.Op = EMcpIrOp::AddNode;
		NewNode.Graph = IrGraph.Name;
		NewNode.Node = Id;
		NewNode.Kind = Spec.Class;
		NewNode.Position = Anchor - FVector2D(260.0 * (Depth + 1), -120.0 * (Fresh % 8));
		Adds.Add(MoveTemp(NewNode));
		++Stats.Added;
	}
	Used.Add(Id);
	const TPair<FString, FString> Result(Id, Nodes.Contains(Id) ? OutputPin(Id, 0) : FString());
	Made.Add(Class, Result);
	for (const TPair<FString, FString>& Prop : Spec.Props)
	{
		SetProp(Id, Prop.Key, Prop.Value);
	}
	for (int32 Index = 0; Index < Local.Children.Num() && Index < Spec.InputOf.Num(); ++Index)
	{
		const int32 Input = Spec.InputOf[Index];
		if (Input == INDEX_NONE)
		{
			continue;
		}
		const FString Pin = Nodes.Contains(Id) ? InputPin(Id, Input, FString()) : NewInputName(Spec.Class, Input);
		const FMcpEClassData& ChildData = Graph.Data(Local.Children[Index]);
		const FMcpENode* Child = Chosen(Local.Children[Index]);
		if (!Spec.ConstPropOf[Index].IsEmpty() && Child && Child->IsNum())
		{
			// A scalar constant goes into the expression's own setting for that input, not a Constant node.
			SetProp(Id, Spec.ConstPropOf[Index], FloatText(ChildData.Const[0]));
			Unwire(Id, Pin);
			continue;
		}
		Wire(Emit(Local.Children[Index], Depth + 1), Id, Pin);
	}
	return Result;
}

bool FWriter::Run(TArray<FMcpIrOp>& Out)
{
	for (const FMcpIrNode& Node : IrGraph.Nodes)
	{
		Nodes.Add(Node.Id, &Node);
		Anchor.X = FMath::Min(Anchor.X, Node.Position.X);
	}
	if (const FMcpIrNode* const* Root = Nodes.Find(TEXT("Material")))
	{
		Anchor = (*Root)->Position;
	}
	for (const FMcpIrEdge& Edge : IrGraph.Edges)
	{
		Current.Add({Edge.ToNode, Edge.ToPin}, {Edge.FromNode, Edge.FromPin});
	}
	// Every consumer reads what the choice computes for its class.
	for (const McpIrEGraph::FConsumer& Consumer : Lowering.Consumers)
	{
		if (Consumer.Node != TEXT("Material"))
		{
			continue; // an opaque expression's inputs are written when it is emitted
		}
		const TPair<FString, FString> From = Emit(Consumer.Class, 0);
		if (!Error.IsEmpty())
		{
			return false;
		}
		Wire(From, Consumer.Node, Consumer.Pin);
	}
	// Function outputs (and any other opaque root) are their own owners: emit them so their inputs are rewritten.
	for (const McpIrEGraph::FConsumer& Consumer : Lowering.Consumers)
	{
		if (Consumer.Node != TEXT("Material") && !Used.Contains(Consumer.Node) && Nodes.Contains(Consumer.Node) &&
			ClassOf(Nodes[Consumer.Node]->Kind) == TEXT("MaterialExpressionFunctionOutput"))
		{
			for (const TPair<FMcpEClassId, McpIrEGraph::FOrigin>& Item : Lowering.Origins)
			{
				if (Item.Value.Node == Consumer.Node)
				{
					Emit(Item.Key, 0);
					break;
				}
			}
		}
		if (!Error.IsEmpty())
		{
			return false;
		}
	}
	// What no longer feeds anything goes, but parameters stay for material instances when asked.
	for (const FString& Id : Lowering.Reachable)
	{
		if (Used.Contains(Id) || (Options.bKeepParameters && Lowering.Parameters.Contains(Id)))
		{
			continue;
		}
		FMcpIrOp Remove;
		Remove.Op = EMcpIrOp::RemoveNode;
		Remove.Graph = IrGraph.Name;
		Remove.Node = Id;
		Removes.Add(MoveTemp(Remove));
		++Stats.Removed;
	}
	Out.Append(Adds);
	Out.Append(Sets);
	Out.Append(Unwires);
	Out.Append(Wires);
	Out.Append(Removes);
	return true;
}

bool Write(const FMcpIrDocument& Document, const FMcpEGraph& Graph, const McpIrEGraph::FLowering& Lowering, const FMcpExtraction& Extraction,
	const FWriteOptions& Options, TArray<FMcpIrOp>& OutOps, McpIrEGraph::FWriteStats& OutStats, FString& OutError)
{
	const FMcpIrGraph* IrGraph = Document.FindGraph(TEXT("Expressions"));
	if (!IrGraph || !Extraction.bOk)
	{
		OutError = IrGraph ? Extraction.Error : TEXT("the material IR has no Expressions graph");
		return false;
	}
	FWriter Writer{*IrGraph, Graph, Lowering, Extraction, Options, OutOps, OutStats};
	if (!Writer.Run(OutOps))
	{
		OutError = Writer.Error;
		return false;
	}
	return true;
}
} // namespace McpMaterialEGraph
