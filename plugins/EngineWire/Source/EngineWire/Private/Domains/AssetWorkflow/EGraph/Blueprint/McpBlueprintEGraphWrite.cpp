// Copyright (c) 2025 EngineWire Contributors
//
// Writing an extracted choice back to one Blueprint graph (McpBlueprintEGraph.h: Write). Each chosen math node is a call
// node kept (one that computed the class before) or added; a literal goes into the pin's default; an opaque node is
// always the node that owns its key. A wire that already brings the chosen value, through knots or not, is left as it
// is, so reroutes stay. Pure nodes nothing reads any more are removed.

#include "Domains/AssetWorkflow/EGraph/Blueprint/McpBlueprintEGraph.h"

namespace McpBlueprintEGraph
{
namespace
{
struct FSource
{
	FString Node, Pin;
	bool bLiteral = false;
	double Value = 0.0;
};

struct FWriter
{
	const FMcpIrGraph& IrGraph;
	const FMcpEGraph& Graph;
	const FBlueprintLowering& Lowering;
	const FMcpExtraction& Extraction;
	McpIrEGraph::FWriteStats& Stats;
	FString Error;
	TArray<FMcpIrOp> Adds, Unwires, Wires, Sets, Removes;
	TMap<FMcpEClassId, FSource> Made;
	TSet<FString> Used, Claimed;
	TMap<FString, const FMcpIrNode*> Nodes;
	TMap<TPair<FString, FString>, TPair<FString, FString>> Current;
	int32 Fresh = 0;

	const FMcpENode* Chosen(FMcpEClassId Class) const
	{
		return Extraction.Choice.Find(Graph.Find(Class));
	}

	FMcpIrOp Op(EMcpIrOp Kind, const FString& Node, const FString& Pin) const
	{
		FMcpIrOp Out;
		Out.Op = Kind;
		Out.Graph = IrGraph.Name;
		Out.Node = Node;
		Out.Pin = Pin;
		return Out;
	}

	// Makes (ToNode, ToPin) read Source, touching nothing when it already does.
	void Connect(const FSource& Source, const FString& ToNode, const FString& ToPin, uint32 Type)
	{
		const TPair<FString, FString>* Now = Current.Find({ToNode, ToPin});
		const TPair<FString, FString>* Routed = Lowering.RoutedFrom.Find({ToNode, ToPin});
		if (!Source.bLiteral && Routed && Routed->Key == Source.Node && Routed->Value == Source.Pin)
		{
			// Kept: the knots on the way stay in use.
			for (const TPair<FString, FString>* At = Now; At && Lowering.Knots.Contains(At->Key); At = Current.Find({At->Key, TEXT("InputPin")}))
			{
				Used.Add(At->Key);
			}
			return;
		}
		if (Now)
		{
			FMcpIrOp Cut = Op(EMcpIrOp::Disconnect, Now->Key, Now->Value);
			Cut.ToNode = ToNode;
			Cut.ToPin = ToPin;
			Unwires.Add(MoveTemp(Cut));
			++Stats.Rewired;
		}
		if (Source.bLiteral)
		{
			FMcpIrOp Set = Op(EMcpIrOp::SetDefault, ToNode, ToPin);
			Set.Value = LiteralText(Source.Value, Type);
			Sets.Add(MoveTemp(Set));
			return;
		}
		FMcpIrOp Link = Op(EMcpIrOp::Connect, Source.Node, Source.Pin);
		Link.ToNode = ToNode;
		Link.ToPin = ToPin;
		Wires.Add(MoveTemp(Link));
	}

	FString OutputPinName(const FString& NodeId, int32 Output) const
	{
		const FMcpIrNode* const* Node = Nodes.Find(NodeId);
		int32 Index = 0;
		for (const FMcpIrPin& Pin : Node ? (*Node)->Pins : TArray<FMcpIrPin>())
		{
			if (Pin.bOutput && Index++ == Output)
			{
				return Pin.Name;
			}
		}
		return FString();
	}

	uint32 PinType(const FString& NodeId, const FString& PinName) const
	{
		const FMcpIrNode* const* Node = Nodes.Find(NodeId);
		const FMcpIrPin* Pin = Node ? (*Node)->FindPin(PinName, false) : nullptr;
		const FString Type = Pin ? Pin->Type : FString();
		return Type == TEXT("bool") ? TypeBool : Type == TEXT("int") ? TypeInt : TypeDouble;
	}

	FSource Emit(FMcpEClassId ClassIn, FVector2D Anchor, int32 Depth)
	{
		const FMcpEClassId Class = Graph.Find(ClassIn);
		if (const FSource* Known = Made.Find(Class))
		{
			return *Known;
		}
		const FMcpENode* Node = Chosen(Class);
		FSource Out;
		if (!Node)
		{
			Error = FString::Printf(TEXT("the extraction has no choice for e%d"), Class);
			return Out;
		}
		if (Node->IsNum())
		{
			Out.bLiteral = true;
			Out.Value = Node->Value;
			return Out;
		}
		if (Node->Op == ProjOp() && Node->Children.Num() == 2)
		{
			// An output of an opaque call: the call's node, at that output.
			const FSource Call = Emit(Node->Children[0], Anchor, Depth);
			const FMcpEClassData& Index = Graph.Data(Node->Children[1]);
			if (Call.Node.IsEmpty() || !Index.bConst || Index.Const.Num() != 1)
			{
				Error = Error.IsEmpty() ? TEXT("an output is not of a node") : Error;
				return Out;
			}
			Out.Node = Call.Node;
			Out.Pin = OutputPinName(Call.Node, static_cast<int32>(Index.Const[0]));
			Made.Add(Class, Out);
			return Out;
		}
		if (IsOpaqueOp(Node->Op))
		{
			const FMcpENode* KeyNode = Chosen(Node->Children[0]);
			const McpIrEGraph::FOrigin* Owner = KeyNode ? OpaqueOwner(Lowering, Graph, KeyNode->Atom, Class) : nullptr;
			if (!Owner)
			{
				Error = TEXT("an opaque value has no node that owns it");
				return Out;
			}
			Out.Node = Owner->Node;
			Made.Add(Class, Out);
			if (!Used.Contains(Owner->Node))
			{
				Used.Add(Owner->Node);
				++Stats.Kept;
				const FVector2D At = Nodes.Contains(Owner->Node) ? Nodes[Owner->Node]->Position : Anchor;
				for (const McpIrEGraph::FConsumer& Input : Lowering.Consumers)
				{
					if (Input.Node == Owner->Node)
					{
						Connect(Emit(Input.Class, At, Depth + 1), Input.Node, Input.Pin, PinType(Input.Node, Input.Pin));
					}
				}
			}
			return Out;
		}
		const FMathFunction* Function = FunctionForOp(Node->Op);
		if (!Function)
		{
			Error = FString::Printf(TEXT("no Kismet function computes %s"), *Node->Op.ToString());
			return Out;
		}
		// Keep a call node that computed this class with this operator, else add one.
		FString Id;
		for (const TPair<FMcpEClassId, McpIrEGraph::FOrigin>& Origin : Lowering.Origins)
		{
			if (Origin.Value.Op == Node->Op && Graph.Find(Origin.Key) == Class && !Claimed.Contains(Origin.Value.Node))
			{
				Id = Origin.Value.Node;
				break;
			}
		}
		const bool bKept = !Id.IsEmpty();
		if (bKept)
		{
			Claimed.Add(Id);
			++Stats.Kept;
		}
		else
		{
			Id = FString::Printf(TEXT("egraph%d"), Fresh++);
			FMcpIrOp Add = Op(EMcpIrOp::AddNode, Id, FString());
			Add.Kind = CallKind(*Function);
			Add.Position = Anchor - FVector2D(240.0 * (Depth + 1), -90.0 * (Fresh % 6));
			Adds.Add(MoveTemp(Add));
			++Stats.Added;
		}
		Used.Add(Id);
		Out.Node = Id;
		Out.Pin = TEXT("ReturnValue");
		Made.Add(Class, Out);
		const FVector2D At = bKept && Nodes.Contains(Id) ? Nodes[Id]->Position : Anchor - FVector2D(240.0 * (Depth + 1), 0.0);
		for (int32 Index = 0; Index < Node->Children.Num() && Index < Function->Inputs.Num(); ++Index)
		{
			Connect(Emit(Node->Children[Index], At, Depth + 1), Id, Function->Inputs[Index], InputType(*Function, Index));
		}
		return Out;
	}

	bool Run(TArray<FMcpIrOp>& Out)
	{
		for (const FMcpIrNode& Node : IrGraph.Nodes)
		{
			Nodes.Add(Node.Id, &Node);
		}
		for (const FMcpIrEdge& Edge : IrGraph.Edges)
		{
			Current.Add({Edge.ToNode, Edge.ToPin}, {Edge.FromNode, Edge.FromPin});
		}
		// Roots: the inputs of impure nodes (an opaque pure node's inputs are written when it is emitted).
		for (const McpIrEGraph::FConsumer& Consumer : Lowering.Consumers)
		{
			const FMcpIrNode* const* Node = Nodes.Find(Consumer.Node);
			if (!Node || !(*Node)->Pins.ContainsByPredicate([](const FMcpIrPin& Pin) { return Pin.Type == TEXT("exec"); }))
			{
				continue;
			}
			Connect(Emit(Consumer.Class, (*Node)->Position, 0), Consumer.Node, Consumer.Pin, PinType(Consumer.Node, Consumer.Pin));
			if (!Error.IsEmpty())
			{
				return false;
			}
		}
		for (const FString& Id : Lowering.Reachable)
		{
			if (!Used.Contains(Id))
			{
				Removes.Add(Op(EMcpIrOp::RemoveNode, Id, FString()));
				++Stats.Removed;
			}
		}
		Out.Append(Adds);
		Out.Append(Unwires);
		Out.Append(Wires);
		Out.Append(Sets);
		Out.Append(Removes);
		return true;
	}
};
} // namespace

bool Write(const FMcpIrDocument& Document, const FString& GraphName, const FMcpEGraph& Graph, const FBlueprintLowering& Lowering,
	const FMcpExtraction& Extraction, TArray<FMcpIrOp>& OutOps, McpIrEGraph::FWriteStats& OutStats, FString& OutError)
{
	const FMcpIrGraph* IrGraph = Document.FindGraph(GraphName);
	if (!IrGraph || !Extraction.bOk)
	{
		OutError = IrGraph ? Extraction.Error : FString::Printf(TEXT("the Blueprint has no graph %s"), *GraphName);
		return false;
	}
	FWriter Writer{*IrGraph, Graph, Lowering, Extraction, OutStats};
	if (!Writer.Run(OutOps))
	{
		OutError = Writer.Error;
		return false;
	}
	return true;
}
} // namespace McpBlueprintEGraph
