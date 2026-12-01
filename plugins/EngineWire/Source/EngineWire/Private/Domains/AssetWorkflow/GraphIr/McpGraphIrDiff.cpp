// Copyright (c) 2025 EngineWire Contributors

#include "Domains/AssetWorkflow/GraphIr/McpGraphIrCore.h"

namespace McpGraphIr
{
namespace
{
// What is wired to each pin of a node, by pin and the kind and pin at the other end: the shape a node keeps when the
// same logic is rebuilt in another asset, where ids differ.
TSet<FString> Signature(const FMcpIrGraph& Graph, const FString& Id)
{
	auto KindOf = [&](const FString& Other)
	{
		const FMcpIrNode* Node = Graph.FindNode(Other);
		return Node ? Node->Kind : FString();
	};
	TSet<FString> Out;
	for (const FMcpIrEdge& Edge : Graph.Edges)
	{
		if (Edge.ToNode == Id)
		{
			Out.Add(FString::Printf(TEXT("i:%s<%s.%s"), *Edge.ToPin, *KindOf(Edge.FromNode), *Edge.FromPin));
		}
		if (Edge.FromNode == Id)
		{
			Out.Add(FString::Printf(TEXT("o:%s>%s.%s"), *Edge.FromPin, *KindOf(Edge.ToNode), *Edge.ToPin));
		}
	}
	return Out;
}

float Jaccard(const TSet<FString>& A, const TSet<FString>& B)
{
	const int32 Union = A.Union(B).Num();
	return Union == 0 ? 1.f : static_cast<float>(A.Intersect(B).Num()) / Union;
}

// The share of values two maps agree on, over the keys either has.
float Agreement(const TMap<FString, FString>& A, const TMap<FString, FString>& B)
{
	TSet<FString> Keys;
	A.GetKeys(Keys);
	for (const TPair<FString, FString>& Pair : B)
	{
		Keys.Add(Pair.Key);
	}
	int32 Same = 0;
	for (const FString& Key : Keys)
	{
		const FString* InA = A.Find(Key);
		const FString* InB = B.Find(Key);
		Same += InA && InB && *InA == *InB ? 1 : 0;
	}
	return Keys.Num() == 0 ? 1.f : static_cast<float>(Same) / Keys.Num();
}

TMap<FString, FString> Defaults(const FMcpIrNode& Node)
{
	TMap<FString, FString> Out;
	for (const FMcpIrPin& Pin : Node.Pins)
	{
		if (!Pin.bOutput && !Pin.Default.IsEmpty())
		{
			Out.Add(Pin.Name, Pin.Default);
		}
	}
	return Out;
}

bool IsWired(const FMcpIrGraph& Graph, const FString& Node, const FString& Pin)
{
	return Graph.Edges.ContainsByPredicate([&](const FMcpIrEdge& Edge) { return Edge.ToNode == Node && Edge.ToPin == Pin; });
}

struct FCandidate
{
	int32 A = 0, B = 0;
	float Score = 0.f;
};

void DiffGraph(const FMcpIrGraph& A, const FMcpIrGraph& B, TArray<FMcpIrOp>& Ops, FDiffStats& Stats,
	TFunctionRef<FString(const FString&, const FString&)> CopyTextOf, bool bPositions)
{
	TMap<FString, FString> BtoA;
	TSet<FString> UsedA;
	for (const FMcpIrNode& Node : B.Nodes)
	{
		const FMcpIrNode* Same = A.FindNode(Node.Id);
		if (Same && Same->Kind == Node.Kind)
		{
			BtoA.Add(Node.Id, Same->Id);
			UsedA.Add(Same->Id);
			++Stats.MatchedById;
		}
	}
	TArray<FCandidate> Candidates;
	for (int32 IndexB = 0; IndexB < B.Nodes.Num(); ++IndexB)
	{
		const FMcpIrNode& NodeB = B.Nodes[IndexB];
		if (BtoA.Contains(NodeB.Id))
		{
			continue;
		}
		const TSet<FString> SigB = Signature(B, NodeB.Id);
		for (int32 IndexA = 0; IndexA < A.Nodes.Num(); ++IndexA)
		{
			const FMcpIrNode& NodeA = A.Nodes[IndexA];
			if (UsedA.Contains(NodeA.Id) || NodeA.Kind != NodeB.Kind)
			{
				continue;
			}
			const float Score = 1.f + (NodeA.Title == NodeB.Title ? 0.5f : 0.f) + Jaccard(Signature(A, NodeA.Id), SigB) +
				0.5f * Agreement(Defaults(NodeA), Defaults(NodeB)) + 0.5f * Agreement(NodeA.Props, NodeB.Props);
			Candidates.Add({IndexA, IndexB, Score});
		}
	}
	Candidates.Sort([](const FCandidate& L, const FCandidate& R) { return L.Score > R.Score; });
	for (const FCandidate& Candidate : Candidates)
	{
		const FString& IdA = A.Nodes[Candidate.A].Id;
		const FString& IdB = B.Nodes[Candidate.B].Id;
		if (!UsedA.Contains(IdA) && !BtoA.Contains(IdB))
		{
			BtoA.Add(IdB, IdA);
			UsedA.Add(IdA);
			++Stats.MatchedByShape;
		}
	}
	auto Op = [&](EMcpIrOp Kind, const FString& Node) -> FMcpIrOp&
	{
		FMcpIrOp& Out = Ops.AddDefaulted_GetRef();
		Out.Op = Kind;
		Out.Graph = B.Name;
		Out.Node = Node;
		return Out;
	};
	for (const FMcpIrNode& Node : A.Nodes)
	{
		if (!UsedA.Contains(Node.Id))
		{
			Op(EMcpIrOp::RemoveNode, Node.Id);
			++Stats.Removed;
		}
	}
	auto MapB = [&](const FString& IdB)
	{
		const FString* InA = BtoA.Find(IdB);
		return InA ? *InA : TEXT("new:") + IdB;
	};
	TArray<FMcpIrOp> Values;
	for (const FMcpIrNode& Node : B.Nodes)
	{
		const FString Id = MapB(Node.Id);
		const FMcpIrNode* Old = A.FindNode(Id);
		bool bCopied = false;
		if (!Old)
		{
			FMcpIrOp& Add = Op(EMcpIrOp::AddNode, Id);
			Add.Kind = Node.Kind;
			Add.Value = CopyTextOf(B.Name, Node.Id);
			Add.Position = Node.Position;
			bCopied = !Add.Value.IsEmpty();
			++Stats.Added;
		}
		else if (bPositions && !Old->Position.Equals(Node.Position, 1.0))
		{
			Op(EMcpIrOp::MoveNode, Id).Position = Node.Position;
		}
		if (bCopied)
		{
			continue;
		}
		for (const TPair<FString, FString>& Prop : Node.Props)
		{
			const FString* Was = Old ? Old->Props.Find(Prop.Key) : nullptr;
			if (!Was || *Was != Prop.Value)
			{
				FMcpIrOp& Set = Values.AddDefaulted_GetRef();
				Set = {EMcpIrOp::SetProp, B.Name, Id, Prop.Key, FString(), FString(), FString(), Prop.Value};
			}
		}
		for (const FMcpIrPin& Pin : Node.Pins)
		{
			const FMcpIrPin* Was = Old ? Old->FindPin(Pin.Name, false) : nullptr;
			if (Pin.bOutput || IsWired(B, Node.Id, Pin.Name) || (Old && !Was) || (Was ? Was->Default == Pin.Default : Pin.Default.IsEmpty()))
			{
				continue;
			}
			FMcpIrOp& Set = Values.AddDefaulted_GetRef();
			Set = {EMcpIrOp::SetDefault, B.Name, Id, Pin.Name, FString(), FString(), FString(), Pin.Default};
		}
	}
	TArray<FMcpIrEdge> Wanted;
	for (const FMcpIrEdge& Edge : B.Edges)
	{
		Wanted.Add({MapB(Edge.FromNode), Edge.FromPin, MapB(Edge.ToNode), Edge.ToPin});
	}
	for (const FMcpIrEdge& Edge : A.Edges)
	{
		if (UsedA.Contains(Edge.FromNode) && UsedA.Contains(Edge.ToNode) && !Wanted.Contains(Edge))
		{
			FMcpIrOp& Cut = Op(EMcpIrOp::Disconnect, Edge.FromNode);
			Cut.Pin = Edge.FromPin;
			Cut.ToNode = Edge.ToNode;
			Cut.ToPin = Edge.ToPin;
		}
	}
	Ops.Append(Values);
	for (const FMcpIrEdge& Edge : Wanted)
	{
		if (!A.Edges.Contains(Edge))
		{
			FMcpIrOp& Link = Op(EMcpIrOp::Connect, Edge.FromNode);
			Link.Pin = Edge.FromPin;
			Link.ToNode = Edge.ToNode;
			Link.ToPin = Edge.ToPin;
		}
	}
}
} // namespace

void Diff(const FMcpIrDocument& From, const FMcpIrDocument& To, TArray<FMcpIrOp>& OutOps, FDiffStats& OutStats,
	TFunctionRef<FString(const FString& Graph, const FString& NodeId)> CopyTextOf, bool bPositions)
{
	for (const FMcpIrGraph& Graph : From.Graphs)
	{
		if (!To.FindGraph(Graph.Name))
		{
			OutStats.GraphsOnlyInFrom.Add(Graph.Name);
		}
	}
	for (const FMcpIrGraph& Graph : To.Graphs)
	{
		if (const FMcpIrGraph* Old = From.FindGraph(Graph.Name))
		{
			DiffGraph(*Old, Graph, OutOps, OutStats, CopyTextOf, bPositions);
		}
		else
		{
			OutStats.GraphsOnlyInTo.Add(Graph.Name);
		}
	}
}
} // namespace McpGraphIr
