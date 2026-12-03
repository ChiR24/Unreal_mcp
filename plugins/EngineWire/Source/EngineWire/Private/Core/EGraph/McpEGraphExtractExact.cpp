// Copyright (c) 2025 EngineWire Contributors
//
// Exact DAG extraction as an answer-set program: one node per needed class, the chosen class graph acyclic by clingo's
// #edge propagator, #minimize over the chosen nodes' costs, started from the greedy choice as a domain heuristic, so the
// first model is the greedy one and every later model is cheaper.

#include "McpEGraph.h"

#include "Core/EGraph/McpEGraphExtractDetail.h"
#include "McpAsp.h"
#include "Misc/StringBuilder.h"

namespace McpEGraphExtractDetail
{
bool SolveExact(const FMcpEGraph& Graph, TConstArrayView<FMcpEClassId> Roots, const FMcpNodeCost& Cost, const TMap<FMcpEClassId, FMcpENode>& Hint,
	double BudgetSeconds, TMap<FMcpEClassId, FMcpENode>& OutChoice, bool& bOutOptimal, double& OutSlack, FString& OutError)
{
	// Only classes some root can reach through a node with a cost, and only nodes whose children all have one.
	TSet<FMcpEClassId> Live;
	{
		TArray<FMcpEClassId> Todo;
		for (const FMcpEClassId Root : Roots)
		{
			Todo.Add(Graph.Find(Root));
		}
		while (Todo.Num() > 0)
		{
			const FMcpEClassId Id = Todo.Pop();
			if (Live.Contains(Id))
			{
				continue;
			}
			Live.Add(Id);
			for (const FMcpENode& Node : Graph.Class(Id).Nodes)
			{
				if (Cost(Graph, Node) >= 0.0)
				{
					for (FMcpEClassId Child : Node.Children)
					{
						Todo.Add(Graph.Find(Child));
					}
				}
			}
		}
	}
	// Integer costs: the solver minimises integers, and its numbers are 32-bit. A thousandth of the unit keeps fractional
	// costs apart unless the largest cost would then pass a billion; then the unit grows so it stays under, and the
	// rounding (half a unit per class each way, so a unit per class between two choices) is reported with the answer (OutSlack).
	double Largest = 0.0;
	for (const FMcpEClassId Id : Live)
	{
		for (const FMcpENode& Node : Graph.Class(Id).Nodes)
		{
			Largest = FMath::Max(Largest, Cost(Graph, Node));
		}
	}
	const double Scale = Largest > 0.0 ? FMath::Min(1000.0, 1e9 / Largest) : 1000.0;
	OutSlack = 1.0 / Scale * Live.Num();
	TStringBuilder<16384> Program;
	TArray<TPair<FMcpEClassId, int32>> NodeIds; // node number -> (class, index in class)
	for (const FMcpEClassId Id : Live)
	{
		const FMcpEClass& EClass = Graph.Class(Id);
		for (int32 Index = 0; Index < EClass.Nodes.Num(); ++Index)
		{
			const FMcpENode& Node = EClass.Nodes[Index];
			const double Own = Cost(Graph, Node);
			if (Own < 0.0)
			{
				continue;
			}
			const int32 N = NodeIds.Add({Id, Index});
			Program << TEXT("node(") << N << TEXT(',') << Id << TEXT(',') << FMath::RoundToInt64(Own * Scale) << TEXT(").\n");
			TSet<FMcpEClassId> Seen;
			for (FMcpEClassId Child : Node.Children)
			{
				const FMcpEClassId C = Graph.Find(Child);
				if (!Seen.Contains(C))
				{
					Seen.Add(C);
					Program << TEXT("child(") << N << TEXT(',') << C << TEXT(").\n");
				}
			}
			const FMcpENode* Hinted = Hint.Find(Id);
			if (Hinted && *Hinted == Node)
			{
				Program << TEXT("hint(") << N << TEXT(").\n");
			}
		}
	}
	for (const FMcpEClassId Root : Roots)
	{
		Program << TEXT("root(") << Graph.Find(Root) << TEXT(").\n");
	}
	Program << TEXT(
		"need(C) :- root(C).\n"
		"1 { sel(N) : node(N,C,_) } 1 :- need(C).\n"
		"need(D) :- sel(N), child(N,D).\n"
		"#edge (C,D) : sel(N), node(N,C,_), child(N,D).\n"
		"#heuristic sel(N) : hint(N). [10,true]\n"
		"#minimize { K,N : sel(N), node(N,_,K) }.\n"
		"#show sel/1.\n");
	McpAsp::FRequest Request;
	Request.Program = FString(Program.ToString());
	Request.MaxModels = 0;
	Request.BudgetSeconds = BudgetSeconds;
	Request.Options = {TEXT("--heuristic=Domain"), TEXT("--opt-mode=opt")};
	const McpAsp::FResult Result = McpAsp::Solve(Request);
	if (Result.Outcome == McpAsp::EOutcome::Error)
	{
		OutError = Result.Error;
		return false;
	}
	if (Result.Models.Num() == 0)
	{
		OutError = Result.Outcome == McpAsp::EOutcome::Unsat ? TEXT("no acyclic choice reaches every root") : TEXT("the solver found no choice within the budget");
		return false;
	}
	OutChoice.Reset();
	for (const McpAsp::FAtom& Atom : Result.Models.Last())
	{
		if (Atom.Name == TEXT("sel") && Atom.Args.Num() == 1)
		{
			const int32 N = FCString::Atoi(*Atom.Args[0]);
			if (NodeIds.IsValidIndex(N))
			{
				OutChoice.Add(NodeIds[N].Key, Graph.Class(NodeIds[N].Key).Nodes[NodeIds[N].Value]);
			}
		}
	}
	bOutOptimal = !Result.bTimedOut;
	return true;
}
} // namespace McpEGraphExtractDetail
