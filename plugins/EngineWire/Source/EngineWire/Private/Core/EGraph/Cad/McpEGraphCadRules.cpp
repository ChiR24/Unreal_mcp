// Copyright (c) 2025 EngineWire Contributors
//
// The CAD decompiler's rewrites (Public/McpEGraphCad.h). A Union of instances is a set, so it is added again in three
// orders a closed form may fit (Szalinski's permutation inverse transformations); split by structure (by mesh, into
// equal-step runs of its order, into rings round its centroid); lifted into a map over lists when its instances share
// a body; and each list gets the closed forms its solvers find. All are custom rules: a Union has any arity.

#include "McpEGraphCad.h"

#include "Core/EGraph/Cad/McpEGraphCadDetail.h"

namespace McpEGraphCadDetail
{
namespace
{
// Every class holding a node of Op (the applier reads that class's nodes).
FMcpRewrite::FSearcher ClassesOf(FName Op)
{
	return [Op](const FMcpEGraph& Graph, TArray<FMcpMatch>& Out, int32 Limit)
	{
		for (FMcpEClassId Class : Graph.ClassesWithOp(Op))
		{
			// mcp-cap: bound (the runner's match limit (McpEGraphPattern.cpp))
			if (Out.Num() >= Limit)
			{
				return;
			}
			Out.Add({Graph.Find(Class), FMcpSubst()});
		}
	};
}

// The flat instance unions of a class: each Union node whose children all read as instances.
TArray<TArray<FInstanceView>> FlatUnions(const FMcpEGraph& Graph, FMcpEClassId Class)
{
	TArray<TArray<FInstanceView>> Out;
	const TArray<FMcpENode> Nodes = Graph.Class(Class).Nodes; // a copy: the appliers add nodes
	for (const FMcpENode& Node : Nodes)
	{
		TArray<FInstanceView> Instances;
		if (Node.Op == Union && ReadInstances(Graph, Node, Instances))
		{
			Out.Add(MoveTemp(Instances));
		}
	}
	return Out;
}

FMcpEClassId ListOf(FMcpEGraph& Graph, FName Op, const TArray<FInstanceView>& Set, FMcpEClassId FInstanceView::* Part)
{
	TArray<FMcpEClassId> Children;
	for (const FInstanceView& View : Set)
	{
		Children.Add(View.*Part);
	}
	return Graph.AddOp(Op, Children);
}

// (MapT P body) when every instance has one (Rotate r (Scale s mesh)) class; else MapTR over one Scale; else MapTRS.
FMcpEClassId Lift(FMcpEGraph& Graph, const TArray<FInstanceView>& Set)
{
	auto Shared = [&Set, &Graph](FMcpEClassId FInstanceView::* Part)
	{
		return !Set.ContainsByPredicate([&](const FInstanceView& V) { return !Graph.Equivalent(V.*Part, Set[0].*Part); });
	};
	if (Set.ContainsByPredicate([&Set](const FInstanceView& V) { return V.Value.Mesh != Set[0].Value.Mesh; }))
	{
		return INDEX_NONE;
	}
	const FMcpEClassId P = ListOf(Graph, List, Set, &FInstanceView::PClass);
	if (Shared(&FInstanceView::RotateClass))
	{
		return Graph.AddOp(MapT, {P, Set[0].RotateClass});
	}
	const FMcpEClassId R = ListOf(Graph, RList, Set, &FInstanceView::RClass);
	if (Shared(&FInstanceView::ScaleClass))
	{
		return Graph.AddOp(MapTR, {P, R, Set[0].ScaleClass});
	}
	return Graph.AddOp(MapTRS, {P, R, ListOf(Graph, List, Set, &FInstanceView::SClass), Set[0].MeshClass});
}

// What a list is a list of: a list that is MapTRS's third argument holds scales.
EListKind KindOf(const FMcpEGraph& Graph, FMcpEClassId Class, FName Op)
{
	if (Op == RList)
	{
		return EListKind::Rotation;
	}
	for (FMcpEClassId Map : Graph.ClassesWithOp(MapTRS))
	{
		for (const FMcpENode& Node : Graph.Class(Map).Nodes)
		{
			if (Node.Op == MapTRS && Node.Children.Num() == 4 && Graph.Equivalent(Node.Children[2], Class))
			{
				return EListKind::Scale;
			}
		}
	}
	return EListKind::Position;
}

int32 SolveLists(FMcpEGraph& Graph, FMcpEClassId Class, FName Op, const FMcpCadOptions& Options)
{
	int32 Changed = 0;
	const TArray<FMcpENode> Nodes = Graph.Class(Class).Nodes;
	for (const FMcpENode& Node : Nodes)
	{
		TArray<FVector> Values;
		for (FMcpEClassId Child : Node.Children)
		{
			if (Node.Op != Op || !ReadVec(Graph, Child, Values.AddDefaulted_GetRef()))
			{
				Values.Reset();
				break;
			}
		}
		if (Values.Num() == 0)
		{
			continue;
		}
		const EListKind Kind = KindOf(Graph, Class, Op);
		const double Tolerance = Kind == EListKind::Rotation ? Options.AngleTolerance : Kind == EListKind::Scale ? Options.ScaleTolerance : Options.PositionTolerance;
		for (const FSolved& Solved : Solve(Values, Kind, Tolerance, Options.MinRun))
		{
			Changed += Join(Graph, Class, Graph.AddTerm(Solved.Term), *(TEXT("solve-") + Solved.Term.Op.ToString().ToLower()));
		}
	}
	return Changed;
}
} // namespace
} // namespace McpEGraphCadDetail

TArray<FMcpRewrite> McpCadRules(const FMcpCadOptions& Options)
{
	// Using-declarations, not a using-directive, so the operator names never meet same-named globals (see McpCadTerm).
	using McpEGraphCadDetail::ClassesOf;
	using McpEGraphCadDetail::FInstanceView;
	using McpEGraphCadDetail::FlatUnions;
	using McpEGraphCadDetail::Join;
	using McpEGraphCadDetail::Lift;
	using McpEGraphCadDetail::List;
	using McpEGraphCadDetail::Orders;
	using McpEGraphCadDetail::Partition;
	using McpEGraphCadDetail::RList;
	using McpEGraphCadDetail::SolveLists;
	using McpEGraphCadDetail::Union;
	using McpEGraphCadDetail::UnionOf;
	TArray<FMcpRewrite> Rules;
	Rules.Add(FMcpRewrite::Custom(TEXT("union-permute"), ClassesOf(Union), [Options](FMcpEGraph& Graph, const FMcpMatch& Match)
	{
		int32 Changed = 0;
		for (const TArray<FInstanceView>& Set : FlatUnions(Graph, Match.Class))
		{
			for (const TArray<FInstanceView>& Order : Orders(Set, Options.PositionTolerance))
			{
				Changed += Join(Graph, Match.Class, UnionOf(Graph, Order), TEXT("union-permute"));
			}
		}
		return Changed;
	}));
	Rules.Add(FMcpRewrite::Custom(TEXT("union-partition"), ClassesOf(Union), [Options](FMcpEGraph& Graph, const FMcpMatch& Match)
	{
		int32 Changed = 0;
		for (const TArray<FInstanceView>& Set : FlatUnions(Graph, Match.Class))
		{
			Changed += Partition(Graph, Match.Class, Set, Options);
		}
		return Changed;
	}));
	Rules.Add(FMcpRewrite::Custom(TEXT("union-lift"), ClassesOf(Union), [](FMcpEGraph& Graph, const FMcpMatch& Match)
	{
		int32 Changed = 0;
		for (const TArray<FInstanceView>& Set : FlatUnions(Graph, Match.Class))
		{
			Changed += Set.Num() > 1 ? Join(Graph, Match.Class, Lift(Graph, Set), TEXT("union-lift")) : 0;
		}
		return Changed;
	}));
	for (FName Op : {List, RList})
	{
		Rules.Add(FMcpRewrite::Custom(TEXT("solve-") + Op.ToString().ToLower(), ClassesOf(Op), [Options, Op](FMcpEGraph& Graph, const FMcpMatch& Match)
		{
			return SolveLists(Graph, Match.Class, Op, Options);
		}));
	}
	return Rules;
}
