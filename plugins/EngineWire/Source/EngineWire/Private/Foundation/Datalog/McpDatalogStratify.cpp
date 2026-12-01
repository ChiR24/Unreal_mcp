// Copyright (c) 2025 EngineWire Contributors
//
// Strata (McpDatalog.h): Tarjan's strongly connected components over the predicates, edges from body to head; a
// negation inside a component is no stratified program, and the components with rules are evaluated in topological order.

#include "Foundation/Datalog/McpDatalog.h"

namespace McpDatalog
{
FString FEngine::Stratify()
{
	// Tarjan's components over the predicates, edge body -> head; they come out in reverse topological order.
	const int32 N = Rels.Num();
	TArray<TArray<TPair<int32, bool>>> Out;
	Out.SetNum(N);
	// An aggregate reads its body's relations whole, as a negation does: they must be complete before it runs.
	const auto Edges = [](const FRule& Rule, TFunctionRef<void(int32 Rel, bool bNegative)> Fn)
	{
		for (const FLiteral& Literal : Rule.Body)
		{
			if (Literal.Kind == FLiteral::EKind::Atom)
			{
				Fn(Literal.Rel, Literal.bNegated);
			}
			else if (Literal.Kind == FLiteral::EKind::Aggregate)
			{
				for (const FLiteral& Inner : Rule.Aggregates[Literal.Agg].Body)
				{
					if (Inner.Kind == FLiteral::EKind::Atom)
					{
						Fn(Inner.Rel, true);
					}
				}
			}
		}
	};
	for (const FRule& Rule : Rules)
	{
		Edges(Rule, [&](int32 Rel, bool bNegative) { Out[Rel].Add({Rule.Head.Rel, bNegative}); });
	}
	TArray<int32> Index, Low, Comp;
	Index.Init(INDEX_NONE, N);
	Low.Init(0, N);
	Comp.Init(INDEX_NONE, N);
	TArray<int32> Stack;
	TArray<bool> OnStack;
	OnStack.Init(false, N);
	int32 Counter = 0, Comps = 0;
	TFunction<void(int32)> Visit = [&](int32 V)
	{
		Index[V] = Low[V] = Counter++;
		Stack.Push(V);
		OnStack[V] = true;
		for (const TPair<int32, bool>& Edge : Out[V])
		{
			if (Index[Edge.Key] == INDEX_NONE)
			{
				Visit(Edge.Key);
				Low[V] = FMath::Min(Low[V], Low[Edge.Key]);
			}
			else if (OnStack[Edge.Key])
			{
				Low[V] = FMath::Min(Low[V], Index[Edge.Key]);
			}
		}
		if (Low[V] == Index[V])
		{
			int32 W;
			do
			{
				W = Stack.Pop();
				OnStack[W] = false;
				Comp[W] = Comps;
			} while (W != V);
			++Comps;
		}
	};
	for (int32 V = 0; V < N; ++V)
	{
		if (Index[V] == INDEX_NONE)
		{
			Visit(V);
		}
	}
	FString Error;
	for (const FRule& Rule : Rules)
	{
		Edges(Rule, [&](int32 Rel, bool bNegative)
		{
			if (bNegative && Error.IsEmpty() && Comp[Rel] == Comp[Rule.Head.Rel])
			{
				Error = FString::Printf(TEXT("%s depends on its own negation or aggregate (through %s): the program is not stratified."),
					*Rels[Rule.Head.Rel].Name, *Rels[Rel].Name);
			}
		});
	}
	if (!Error.IsEmpty())
	{
		return Error;
	}
	// Components numbered in reverse topological order: the stratum of a head is Comps - 1 - its component.
	TArray<int32> StratumOfComp;
	StratumOfComp.Init(INDEX_NONE, Comps);
	for (int32 At = 0; At < Rules.Num(); ++At)
	{
		const int32 C = Comp[Rules[At].Head.Rel];
		StratumOfComp[C] = Comps - 1 - C;
	}
	TMap<int32, int32> Dense; // only components with rules become strata, in order
	TArray<int32> Order;
	for (int32 C = Comps - 1; C >= 0; --C)
	{
		if (StratumOfComp[C] != INDEX_NONE)
		{
			Dense.Add(C, Order.Add(C));
		}
	}
	Strata.SetNum(Order.Num());
	for (int32 At = 0; At < Rules.Num(); ++At)
	{
		const int32 S = Dense[Comp[Rules[At].Head.Rel]];
		Rules[At].Stratum = S;
		Rels[Rules[At].Head.Rel].Stratum = S;
		Strata[S].Add(At);
	}
	return FString();
}

} // namespace McpDatalog
