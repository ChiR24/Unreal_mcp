// Copyright (c) 2025 EngineWire Contributors
//
// Lowering a Material's graph IR (McpMaterialEGraph.h: Lower): pins, properties, inputs (a wire, else the
// expression's own constant), math and opaque nodes, and the walk from each material output.

#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraph.h"

#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraphLowerer.h"
#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraphOps.h"
#include "Misc/SecureHash.h"

namespace McpMaterialEGraph
{
TArray<const FMcpIrPin*> FLowerer::Pins(const FMcpIrNode& Node, bool bOutput)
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

int32 FLowerer::OutputIndex(const FMcpIrNode& Node, const FString& Pin)
{
	const TArray<const FMcpIrPin*> Outputs = Pins(Node, true);
	for (int32 Index = 0; Index < Outputs.Num(); ++Index)
	{
		if (Outputs[Index]->Name == Pin)
		{
			return Index;
		}
	}
	return 0;
}

double FLowerer::Prop(const FMcpIrNode& Node, const TCHAR* Name, double Default)
{
	const FString* Text = Node.Props.Find(Name);
	return Text && !Text->IsEmpty() ? F32(FCString::Atod(**Text)) : Default;
}

bool FLowerer::BoolProp(const FMcpIrNode& Node, const TCHAR* Name)
{
	const FString* Text = Node.Props.Find(Name);
	return Text && (Text->Equals(TEXT("True"), ESearchCase::IgnoreCase) || *Text == TEXT("1"));
}

TArray<double> FLowerer::Color(const FMcpIrNode& Node, const TCHAR* Name)
{
	TArray<double> Values = {0.0, 0.0, 0.0, 0.0};
	if (const FString* Text = Node.Props.Find(Name))
	{
		const TCHAR* Keys[] = {TEXT("R="), TEXT("G="), TEXT("B="), TEXT("A=")};
		for (int32 Index = 0; Index < 4; ++Index)
		{
			const int32 At = Text->Find(Keys[Index], ESearchCase::CaseSensitive);
			if (At != INDEX_NONE)
			{
				Values[Index] = F32(FCString::Atod(**Text + At + 2));
			}
		}
	}
	return Values;
}

FMcpEClassId FLowerer::Input(const FMcpIrNode& Node, int32 Index, const TCHAR* ConstProp, double ConstDefault)
{
	const TArray<const FMcpIrPin*> Inputs = Pins(Node, false);
	if (Inputs.IsValidIndex(Index))
	{
		if (const TPair<FString, FString>* Wire = Wires.Find({Node.Id, Inputs[Index]->Name}))
		{
			return Output(Wire->Key, Wire->Value);
		}
	}
	if (ConstProp)
	{
		const double Value = Prop(Node, ConstProp, ConstDefault);
		return Options.Site ? Options.Site(Graph, Node.Id, ConstProp, Inputs.IsValidIndex(Index) ? Inputs[Index]->Name : FString(), 0, Value)
							: Graph.AddNum(Value);
	}
	FMcpENode Empty;
	Empty.Op = None;
	return Graph.Add(MoveTemp(Empty));
}

bool FLowerer::IsWired(const FMcpIrNode& Node, int32 Index) const
{
	const TArray<const FMcpIrPin*> Inputs = Pins(Node, false);
	return Inputs.IsValidIndex(Index) && Wires.Contains({Node.Id, Inputs[Index]->Name});
}

FMcpEClassId FLowerer::Math(const FMcpIrNode& Node, FName Op, TConstArrayView<FMcpEClassId> Children)
{
	const FMcpEClassId Made = Graph.AddOp(Op, Children);
	Out.Origins.Add(Made, {Node.Id, 0, Op});
	++Out.MathNodes;
	return Made;
}

FMcpEClassId FLowerer::Opaque(const FMcpIrNode& Node, int32 OutputIndex)
{
	const FString Class = ClassOf(Node.Kind);
	// The key: class, every setting, the output. Two expressions with one key and equal inputs are the same value.
	TArray<FString> Keys;
	Node.Props.GetKeys(Keys);
	Keys.Sort();
	FString Text = Node.Kind + TEXT("#") + FString::FromInt(OutputIndex);
	for (const FString& Key : Keys)
	{
		// Editor-only arrangement of a parameter does not change what it computes. Without defaults in the key, a
		// parameter is its name: what an instance of a shared parent sets, a texture parameter's texture too. A static
		// parameter keeps its default: an instance that sets it compiles a shader permutation of its own.
		const bool bOverridable = !Options.bParameterDefaultsInKey && IsParameterClass(Class) && !Class.Contains(TEXT("Static"))
			&& (Key == TEXT("DefaultValue") || (Key == TEXT("Texture") && Class.Contains(TEXT("Texture"))));
		if (Key == TEXT("Group") || Key == TEXT("SortPriority") || bOverridable)
		{
			continue;
		}
		Text += TEXT("|") + Key + TEXT("=") + Node.Props[Key];
	}
	if (Text.Len() > 512)
	{
		FSHAHash Hash;
		FSHA1::HashBuffer(*Text, Text.Len() * sizeof(TCHAR), Hash.Hash);
		Text = Class + TEXT("#") + FString::FromInt(OutputIndex) + TEXT("#") + Hash.ToString();
	}
	const FName Key(*Text);
	FMcpENode Made;
	Made.Op = OpaqueOp(Class);
	Made.Value = WidthOf ? WidthOf(Node.Id, OutputIndex) : 0;
	Made.Children.Add(Graph.AddSym(Key));
	const TArray<const FMcpIrPin*> Inputs = Pins(Node, false);
	for (int32 Index = 0; Index < Inputs.Num(); ++Index)
	{
		const bool bWired = IsWired(Node, Index);
		const FMcpEClassId Child = Input(Node, Index, nullptr, 0.0);
		Made.Children.Add(Child);
		if (bWired)
		{
			Out.Consumers.Add({Node.Id, Inputs[Index]->Name, Index, Child});
		}
	}
	const FMcpEClassId Id = Graph.Add(MoveTemp(Made));
	Out.OpaqueOwners.Add(Key, TPair<FMcpEClassId, McpIrEGraph::FOrigin>(Id, McpIrEGraph::FOrigin{Node.Id, OutputIndex, OpaqueOp(Class)}));
	Out.Origins.Add(Id, {Node.Id, OutputIndex, OpaqueOp(Class)});
	if (IsParameterClass(Class) && Class != TEXT("MaterialExpressionStaticSwitchParameter"))
	{
		Out.Parameters.Add(Node.Id);
	}
	++Out.OpaqueNodes;
	return Id;
}

FMcpEClassId FLowerer::Output(const FString& NodeId, const FString& Pin)
{
	const FMcpIrNode* const* Found = Nodes.Find(NodeId);
	if (!Found)
	{
		Error = FString::Printf(TEXT("an edge comes from %s, which is not in the graph"), *NodeId);
		FMcpENode Empty;
		Empty.Op = None;
		return Graph.Add(MoveTemp(Empty));
	}
	const int32 Index = OutputIndex(**Found, Pin);
	const FString Key = NodeId + TEXT("#") + FString::FromInt(Index);
	if (const FMcpEClassId* Known = Memo.Find(Key))
	{
		return *Known;
	}
	if (Visiting.Contains(Key))
	{
		Error = FString::Printf(TEXT("the graph has a cycle through %s"), *NodeId);
		FMcpENode Empty;
		Empty.Op = None;
		return Graph.Add(MoveTemp(Empty));
	}
	Visiting.Add(Key);
	Out.Reachable.Add(NodeId);
	const FMcpEClassId Made = Lower(**Found, Index);
	Visiting.Remove(Key);
	Memo.Add(Key, Made);
	return Made;
}

bool Lower(const FMcpIrDocument& Document, const FWidthOf& WidthOf, FMcpEGraph& Graph, McpIrEGraph::FLowering& Out, FString& OutError, const FLowerOptions& Options)
{
	if (Document.Family != TEXT("material"))
	{
		OutError = FString::Printf(TEXT("the e-graph material simplifier reads material graphs, not %s"), *Document.Family);
		return false;
	}
	const FMcpIrGraph* IrGraph = Document.FindGraph(TEXT("Expressions"));
	if (!IrGraph)
	{
		OutError = TEXT("the material IR has no Expressions graph");
		return false;
	}
	FLowerer Lowerer{*IrGraph, WidthOf, Graph, Out, Options};
	for (const FMcpIrNode& Node : IrGraph->Nodes)
	{
		Lowerer.Nodes.Add(Node.Id, &Node);
	}
	for (const FMcpIrEdge& Edge : IrGraph->Edges)
	{
		Lowerer.Wires.Add({Edge.ToNode, Edge.ToPin}, {Edge.FromNode, Edge.FromPin});
	}
	// Roots: the material's wired outputs, and every Function Output of a material function.
	for (const FMcpIrNode& Node : IrGraph->Nodes)
	{
		if (Node.Id == TEXT("Material"))
		{
			const TArray<const FMcpIrPin*> Inputs = FLowerer::Pins(Node, false);
			for (int32 Index = 0; Index < Inputs.Num(); ++Index)
			{
				if (const TPair<FString, FString>* Wire = Lowerer.Wires.Find({Node.Id, Inputs[Index]->Name}))
				{
					const FMcpEClassId Class = Lowerer.Output(Wire->Key, Wire->Value);
					Out.Consumers.Add({Node.Id, Inputs[Index]->Name, Index, Class});
				}
			}
		}
		else if (ClassOf(Node.Kind) == TEXT("MaterialExpressionFunctionOutput"))
		{
			Lowerer.Output(Node.Id, FString());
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
} // namespace McpMaterialEGraph
