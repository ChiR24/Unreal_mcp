// Copyright (c) 2025 EngineWire Contributors
//
// Anti-unification of e-classes for library learning (Public/McpEGraphBabble.h), after babble's section 4: the
// generalizations of two classes are a variable for the pair, and, for every pair of their nodes with one operator,
// that operator over the generalizations of the children's pairs. Memoized by the ordered pair; a pair met again while
// it is being generalized (a cycle of the e-graph) is only its variable.

#include "Core/EGraph/Babble/McpEGraphBabbleDetail.h"

namespace McpEGraphBabbleDetail
{
int32 ConcreteLeaves(const FMcpTerm& Term)
{
	int32 Count = Term.Children.Num() == 0 && !IsVar(Term) ? 1 : 0;
	for (const FMcpTerm& Child : Term.Children)
	{
		Count += ConcreteLeaves(Child);
	}
	return Count;
}

namespace
{
class FAntiUnifier
{
public:
	FAntiUnifier(const FMcpEGraph& InGraph, const FMcpLibOptions& InOptions)
		: Graph(InGraph), Options(InOptions)
	{
	}

	const TArray<FMcpTerm>& Generalize(FMcpEClassId A, FMcpEClassId B)
	{
		A = Graph.Find(A);
		B = Graph.Find(B);
		const TPair<FMcpEClassId, FMcpEClassId> Key(A, B);
		if (const TArray<FMcpTerm>* Known = Memo.Find(Key))
		{
			return *Known;
		}
		TArray<FMcpTerm> Out;
		const bool bVar = CanAbstract(A) && CanAbstract(B);
		if (bVar)
		{
			Out.Add(FMcpTerm::Sym(FName(*FString::Printf(TEXT("?c%d_%d"), A, B))));
		}
		if (A == B)
		{
			FMcpTerm Concrete;
			if (Small(A, Options.MaxConcreteSize, Concrete))
			{
				Out.Insert(MoveTemp(Concrete), 0);
			}
		}
		else if (!Active.Contains(Key) && Memo.Num() < Options.MaxPairs)
		{
			Active.Add(Key);
			TArray<FMcpTerm> Made = Nodes(A, B);
			Active.Remove(Key);
			Made.Append(MoveTemp(Out));
			Out = MoveTemp(Made);
		}
		return Memo.Add(Key, MoveTemp(Out));
	}

	int32 Pairs() const { return Memo.Num(); }

private:
	bool CanAbstract(FMcpEClassId Class) const
	{
		if (Options.CanAbstract)
		{
			return Options.CanAbstract(Graph, Class);
		}
		return !Graph.Class(Class).Nodes.ContainsByPredicate([](const FMcpENode& Node) { return Node.IsSym(); });
	}

	// The smallest term of the class within Budget nodes (a leaf first), for a place where both sides are this class.
	bool Small(FMcpEClassId Class, int32 Budget, FMcpTerm& Out) const
	{
		if (Budget <= 0)
		{
			return false;
		}
		for (int32 Pass = 0; Pass < 2; ++Pass)
		{
			for (const FMcpENode& Node : Graph.Class(Class).Nodes)
			{
				if ((Pass == 0) != (Node.Children.Num() == 0))
				{
					continue;
				}
				FMcpTerm Term;
				Term.Op = Node.Op;
				Term.Value = Node.Value;
				Term.Atom = Node.Atom;
				bool bOk = true;
				for (FMcpEClassId Child : Node.Children)
				{
					bOk = bOk && Graph.Find(Child) != Class && Small(Child, Budget - 1, Term.Children.AddDefaulted_GetRef());
				}
				if (bOk && BodySize(Term) <= Budget)
				{
					Out = MoveTemp(Term);
					return true;
				}
			}
		}
		return false;
	}

	// The operator over the children's generalizations, for every node pair of one shape, most specific first.
	TArray<FMcpTerm> Nodes(FMcpEClassId A, FMcpEClassId B)
	{
		TArray<FMcpTerm> Out;
		TSet<FString> Seen;
		const TArray<FMcpENode> NodesA = Graph.Class(A).Nodes, NodesB = Graph.Class(B).Nodes; // copies: memo grows
		for (const FMcpENode& NodeA : NodesA)
		{
			for (const FMcpENode& NodeB : NodesB)
			{
				if (NodeA.Children.Num() == 0 || !NodeA.SameShape(NodeB))
				{
					continue;
				}
				TArray<TArray<FMcpTerm>> Kids;
				bool bAll = true;
				for (int32 Index = 0; Index < NodeA.Children.Num() && bAll; ++Index)
				{
					Kids.Add(Generalize(NodeA.Children[Index], NodeB.Children[Index]));
					bAll = Kids.Last().Num() > 0;
				}
				if (!bAll)
				{
					continue;
				}
				// The product of the children's lists in order (each most specific first), up to the pair's share.
				TArray<int32> Pick;
				Pick.SetNumZeroed(Kids.Num());
				for (int32 Made = 0; Made < Options.PatternsPerPair * 4 && Out.Num() < Options.PatternsPerPair; ++Made)
				{
					FMcpTerm Term;
					Term.Op = NodeA.Op;
					Term.Value = NodeA.Value;
					Term.Atom = NodeA.Atom;
					for (int32 Index = 0; Index < Kids.Num(); ++Index)
					{
						Term.Children.Add(Kids[Index][Pick[Index]]);
					}
					const FString Text = Term.ToString();
					if (BodySize(Term) <= Options.MaxBodySize && !Seen.Contains(Text))
					{
						Seen.Add(Text);
						Out.Add(MoveTemp(Term));
					}
					int32 Digit = Kids.Num() - 1;
					while (Digit >= 0 && ++Pick[Digit] == Kids[Digit].Num())
					{
						Pick[Digit--] = 0;
					}
					if (Digit < 0)
					{
						break;
					}
				}
			}
		}
		Out.StableSort([](const FMcpTerm& X, const FMcpTerm& Y) { return BodySize(X) > BodySize(Y); });
		return Out;
	}

	const FMcpEGraph& Graph;
	const FMcpLibOptions& Options;
	TMap<TPair<FMcpEClassId, FMcpEClassId>, TArray<FMcpTerm>> Memo;
	TSet<TPair<FMcpEClassId, FMcpEClassId>> Active;
};
} // namespace

TArray<FCandidate> AntiUnify(const FMcpEGraph& Graph, const TSet<FMcpEClassId>& Classes, const FMcpLibOptions& Options, int32& OutPairs)
{
	// Classes by the operators of their nodes, in id order so the result does not depend on hashing.
	TArray<FMcpEClassId> Sorted = Classes.Array();
	Sorted.Sort();
	TMap<FName, TArray<FMcpEClassId>> ByOp;
	for (FMcpEClassId Class : Sorted)
	{
		for (const FMcpENode& Node : Graph.Class(Class).Nodes)
		{
			if (Node.Children.Num() > 0)
			{
				TArray<FMcpEClassId>& List = ByOp.FindOrAdd(Node.Op);
				if (List.Num() == 0 || List.Last() != Class)
				{
					List.Add(Class);
				}
			}
		}
	}
	FAntiUnifier Unifier(Graph, Options);
	TMap<FString, FCandidate> Found;
	int32 Top = 0;
	for (const TPair<FName, TArray<FMcpEClassId>>& Group : ByOp)
	{
		for (int32 I = 0; I < Group.Value.Num() && Top < Options.MaxTopPairs; ++I)
		{
			for (int32 J = I + 1; J < Group.Value.Num() && Top < Options.MaxTopPairs; ++J, ++Top)
			{
				for (const FMcpTerm& Pattern : Unifier.Generalize(Group.Value[I], Group.Value[J]))
				{
					FCandidate Candidate;
					TArray<FName> Names;
					Candidate.Body = Canonical(Pattern, Candidate.Arity, &Names);
					Candidate.Size = BodySize(Candidate.Body);
					if (!IsVar(Pattern) && Candidate.Size >= 2 && Candidate.Arity <= Options.MaxArity && ConcreteLeaves(Candidate.Body) >= Options.MinConcreteLeaves)
					{
						// Both classes of the pair are instances of the pattern: its uses so far, before any e-matching.
						FCandidate& Entry = Found.FindOrAdd(Candidate.Body.ToString(), MoveTemp(Candidate));
						// A variable ?cA_B stands for class A in the first of the pair and B in the second.
						FMcpSubst First, Second;
						for (int32 Var = 0; Var < Names.Num(); ++Var)
						{
							FString Left, Right;
							Names[Var].ToString().Mid(2).Split(TEXT("_"), &Left, &Right);
							const FName Name(*FString::Printf(TEXT("?x%d"), Var));
							First.Set(Name, FCString::Atoi(*Left));
							Second.Set(Name, FCString::Atoi(*Right));
						}
						Entry.Sites.FindOrAdd(Group.Value[I], MoveTemp(First));
						Entry.Sites.FindOrAdd(Group.Value[J], MoveTemp(Second));
						Entry.Uses = Entry.Sites.Num();
						Entry.Saving = Entry.Uses * (Entry.Size - 1.0) - Entry.Size;
					}
				}
			}
		}
	}
	OutPairs = Unifier.Pairs();
	TArray<FCandidate> Out;
	Found.GenerateValueArray(Out);
	Out.Sort([](const FCandidate& X, const FCandidate& Y) { return X.Body.ToString() < Y.Body.ToString(); });
	return Out;
}
} // namespace McpEGraphBabbleDetail
