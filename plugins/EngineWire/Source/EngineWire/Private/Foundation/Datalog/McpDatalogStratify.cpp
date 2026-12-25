// Copyright (c) 2025 EngineWire Contributors
//
// Strata (McpDatalog.h): Tarjan's strongly connected components over the predicates, edges from body to head; a
// negation inside a component is no stratified program, and the components with rules are evaluated in topological order.

#include "Foundation/Datalog/McpDatalog.h"

#include "Foundation/Solvers/McpStrongComponents.h"

namespace McpDatalog
{
FString FEngine::Stratify()
{
	// The components over the predicates, edge body -> head; they come out in reverse topological order.
	TArray<TArray<int32>> Out;
	Out.SetNum(Rels.Num());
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
		Edges(Rule, [&](int32 Rel, bool) { Out[Rel].Add(Rule.Head.Rel); });
	}
	const TArray<int32> Comp = McpStrongComponents(Out);
	const int32 Comps = FMath::Max(Comp) + 1;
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
