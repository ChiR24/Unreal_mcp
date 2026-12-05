// Copyright (c) 2025 EngineWire Contributors
//
// Lowering one Blueprint graph's IR to e-graph terms (McpBlueprintEGraph.h: Lower). Roots are the wired value inputs of
// impure nodes (the ones with exec pins); each value is the modelled math, a knot's routed value, or an opaque node.

#include "Domains/AssetWorkflow/EGraph/Blueprint/McpBlueprintEGraph.h"

#include "Algo/Find.h"

namespace McpBlueprintEGraph
{
namespace
{
uint32 TypeOf(const FString& PinType)
{
	if (PinType == TEXT("real:double") || PinType == TEXT("real:float") || PinType == TEXT("real") || PinType == TEXT("float") || PinType == TEXT("double"))
	{
		return TypeDouble;
	}
	return PinType == TEXT("int") ? TypeInt : PinType == TEXT("bool") ? TypeBool : 0u;
}

bool IsExec(const FMcpIrPin& Pin)
{
	return Pin.Type == TEXT("exec");
}

// A literal input as Kismet reads it: its default text by pin type.
double Literal(const FMcpIrPin& Pin)
{
	if (TypeOf(Pin.Type) == TypeBool)
	{
		return Pin.Default.Equals(TEXT("true"), ESearchCase::IgnoreCase) ? 1.0 : 0.0;
	}
	const double Value = Pin.Default.IsEmpty() ? 0.0 : FCString::Atod(*Pin.Default);
	return Pin.Type == TEXT("real:float") ? static_cast<double>(static_cast<float>(Value)) : Value; // a float pin holds a float
}

struct FLowerer
{
	const FMcpIrGraph& IrGraph;
	FMcpEGraph& Graph;
	FBlueprintLowering& Out;
	TMap<FString, const FMcpIrNode*> Nodes;
	TMap<TPair<FString, FString>, TPair<FString, FString>> Wires;
	TMap<FString, FMcpEClassId> Memo;
	TMap<FString, FMcpEClassId> Calls;
	TSet<FString> Visiting;
	FString Error;

	bool IsImpure(const FMcpIrNode& Node) const
	{
		return Node.Pins.ContainsByPredicate(IsExec);
	}

	// Where a wire into (node, pin) comes from once knots are passed through.
	TPair<FString, FString> Routed(TPair<FString, FString> From) const
	{
		for (int32 Guard = 0; Guard < 256; ++Guard)
		{
			const FMcpIrNode* const* Node = Nodes.Find(From.Key);
			const TPair<FString, FString>* Next = Node && (*Node)->Kind == TEXT("K2Node_Knot") ? Wires.Find({From.Key, TEXT("InputPin")}) : nullptr;
			if (!Next)
			{
				break;
			}
			From = *Next;
		}
		return From;
	}

	FMcpEClassId Input(const FMcpIrNode& Node, const FMcpIrPin& Pin)
	{
		if (const TPair<FString, FString>* Wire = Wires.Find({Node.Id, Pin.Name}))
		{
			return Value(Wire->Key, Wire->Value);
		}
		return Graph.AddNum(Literal(Pin));
	}

	// One opaque call per node, whatever outputs are read (so a call counts once), and (Out call index) per output.
	FMcpEClassId Opaque(const FMcpIrNode& Node, const FMcpIrPin& Output)
	{
		int32 OutputIndex = 0;
		for (const FMcpIrPin& Pin : Node.Pins)
		{
			if (&Pin == &Output)
			{
				break;
			}
			OutputIndex += Pin.bOutput ? 1 : 0;
		}
		FMcpENode Projection;
		Projection.Op = ProjOp();
		Projection.Value = TypeOf(Output.Type);
		Projection.Children = {OpaqueCall(Node), Graph.AddNum(OutputIndex)};
		return Graph.Add(MoveTemp(Projection));
	}

	FMcpEClassId OpaqueCall(const FMcpIrNode& Node)
	{
		if (const FMcpEClassId* Known = Calls.Find(Node.Id))
		{
			return *Known;
		}
		FString Key = Node.Kind;
		TArray<FMcpEClassId> Children;
		TArray<FString> Literals;
		TArray<const FMcpIrPin*> Wired;
		for (const FMcpIrPin& Pin : Node.Pins)
		{
			if (Pin.bOutput || IsExec(Pin))
			{
				continue;
			}
			if (Wires.Contains({Node.Id, Pin.Name}) && !IsImpure(Node))
			{
				Wired.Add(&Pin);
			}
			else
			{
				Literals.Add(Pin.Name + TEXT("=") + Pin.Default);
			}
		}
		Literals.Sort();
		Key += TEXT("|") + FString::Join(Literals, TEXT("|"));
		// Impure outputs and nondeterministic pure calls are each their own value.
		if (IsImpure(Node) || !IsDeterministic(Node.Kind))
		{
			Key += TEXT("#") + Node.Id;
		}
		const FName KeyName(*Key.Left(NAME_SIZE - 1));
		Children.Add(Graph.AddSym(KeyName));
		for (const FMcpIrPin* Pin : Wired)
		{
			const FMcpEClassId Child = Input(Node, *Pin);
			Children.Add(Child);
			Out.Consumers.Add({Node.Id, Pin->Name, Children.Num() - 2, Child});
		}
		FMcpENode Made;
		Made.Op = OpaqueOp(Node.Kind);
		Made.Value = IsImpure(Node) ? 1.0 : 0.0; // an impure node's value costs no pure call
		Made.Children.Append(Children);
		const FMcpEClassId Class = Graph.Add(MoveTemp(Made));
		Calls.Add(Node.Id, Class);
		Out.OpaqueNodes += Out.OpaqueOwners.Contains(KeyName) ? 0 : 1;
		Out.OpaqueOwners.Add(KeyName, TPair<FMcpEClassId, McpIrEGraph::FOrigin>(Class, McpIrEGraph::FOrigin{Node.Id, 0, NAME_None}));
		return Class;
	}

	FMcpEClassId Value(const FString& NodeId, const FString& PinName)
	{
		const FString MemoKey = NodeId + TEXT("#") + PinName;
		if (const FMcpEClassId* Known = Memo.Find(MemoKey))
		{
			return *Known;
		}
		const FMcpIrNode* const* Found = Nodes.Find(NodeId);
		const FMcpIrPin* Output = Found ? (*Found)->FindPin(PinName, true) : nullptr;
		if (!Output || Visiting.Contains(NodeId))
		{
			Error = FString::Printf(TEXT("pin %s.%s %s"), *NodeId, *PinName, Output ? TEXT("is on a cycle") : TEXT("is not in the graph"));
			return Graph.AddSym(TEXT("missing"));
		}
		const FMcpIrNode& Node = **Found;
		if (!IsImpure(Node))
		{
			Out.Reachable.Add(Node.Id); // pure: a writer may remove it once nothing reads it
		}
		Visiting.Add(Node.Id);
		FMcpEClassId Class = INDEX_NONE;
		const FMcpIrPin* Routed = Node.Kind == TEXT("K2Node_Knot") ? Node.FindPin(TEXT("InputPin"), false) : nullptr;
		if (Routed && Wires.Contains({Node.Id, Routed->Name}))
		{
			Out.Knots.Add(Node.Id);
			Class = Input(Node, *Routed);
		}
		else if (const FMcpIrPin* LiteralPin = IsLiteralCall(Node.Kind) && !IsImpure(Node) ? Node.FindPin(TEXT("Value"), false) : nullptr)
		{
			Class = Input(Node, *LiteralPin);
		}
		else if (const FMathFunction* Function = IsImpure(Node) ? nullptr : FunctionForKind(Node.Kind))
		{
			TArray<const FMcpIrPin*> Inputs;
			for (const TCHAR* Name : Function->Inputs)
			{
				Inputs.Add(Node.FindPin(Name, false));
			}
			const int32 Extra = Node.Pins.FilterByPredicate([](const FMcpIrPin& Pin) { return !Pin.bOutput && !IsExec(Pin); }).Num() - Inputs.Num();
			if (!Inputs.Contains(nullptr) && Extra == 0)
			{
				TArray<FMcpEClassId> Children;
				for (const FMcpIrPin* Pin : Inputs)
				{
					Children.Add(Input(Node, *Pin));
				}
				Class = Graph.AddOp(Function->Op, Children);
				Out.Origins.Add(Class, {Node.Id, 0, Function->Op});
				++Out.MathNodes;
			}
		}
		if (Class == INDEX_NONE)
		{
			Class = Opaque(Node, *Output);
		}
		Visiting.Remove(Node.Id);
		Memo.Add(MemoKey, Class);
		return Class;
	}
};
} // namespace

bool Lower(const FMcpIrDocument& Document, const FString& GraphName, FMcpEGraph& Graph, FBlueprintLowering& Out, FString& OutError)
{
	const FMcpIrGraph* IrGraph = Document.Family == TEXT("blueprint") ? Document.FindGraph(GraphName) : nullptr;
	if (!IrGraph)
	{
		OutError = Document.Family == TEXT("blueprint") ? FString::Printf(TEXT("the Blueprint has no graph %s"), *GraphName) : TEXT("the asset is not a Blueprint");
		return false;
	}
	FLowerer Lowerer{*IrGraph, Graph, Out};
	for (const FMcpIrNode& Node : IrGraph->Nodes)
	{
		Lowerer.Nodes.Add(Node.Id, &Node);
	}
	for (const FMcpIrEdge& Edge : IrGraph->Edges)
	{
		Lowerer.Wires.Add({Edge.ToNode, Edge.ToPin}, {Edge.FromNode, Edge.FromPin});
	}
	for (const TPair<TPair<FString, FString>, TPair<FString, FString>>& Wire : Lowerer.Wires)
	{
		Out.RoutedFrom.Add(Wire.Key, Lowerer.Routed(Wire.Value));
	}
	// Roots: every wired value input of an impure node (pure inputs are reached from these).
	for (const FMcpIrNode& Node : IrGraph->Nodes)
	{
		if (!Lowerer.IsImpure(Node))
		{
			continue;
		}
		int32 Index = 0;
		for (const FMcpIrPin& Pin : Node.Pins)
		{
			if (!Pin.bOutput && !IsExec(Pin) && Lowerer.Wires.Contains({Node.Id, Pin.Name}))
			{
				Out.Consumers.Add({Node.Id, Pin.Name, Index++, Lowerer.Input(Node, Pin)});
			}
		}
	}
	Graph.Rebuild();
	if (!Lowerer.Error.IsEmpty())
	{
		OutError = Lowerer.Error;
		return false;
	}
	return true;
}
} // namespace McpBlueprintEGraph
