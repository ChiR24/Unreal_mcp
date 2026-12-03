// Copyright (c) 2025 EngineWire Contributors
//
// Library learning (Public/McpEGraphBabble.h): candidates by anti-unification, the ones that save size, application
// nodes joined to the classes they match, the libraries chosen by beam extraction, and the corpus extracted with them.

#include "McpEGraphBabble.h"

#include "Core/EGraph/Babble/McpEGraphBabbleDetail.h"
#include "HAL/PlatformTime.h"

namespace McpEGraphBabbleDetail
{
bool IsVar(const FMcpTerm& Term)
{
	return Term.IsSym() && Term.Atom.ToString().StartsWith(TEXT("?"));
}

int32 BodySize(const FMcpTerm& Pattern)
{
	int32 Size = IsVar(Pattern) ? 0 : 1;
	for (const FMcpTerm& Child : Pattern.Children)
	{
		Size += BodySize(Child);
	}
	return Size;
}

namespace
{
FMcpTerm Rename(const FMcpTerm& Term, TMap<FName, FName>& Names)
{
	if (IsVar(Term))
	{
		if (const FName* Known = Names.Find(Term.Atom))
		{
			return FMcpTerm::Sym(*Known);
		}
		return FMcpTerm::Sym(Names.Add(Term.Atom, FName(*FString::Printf(TEXT("?x%d"), Names.Num()))));
	}
	FMcpTerm Out = Term;
	for (FMcpTerm& Child : Out.Children)
	{
		Child = Rename(Child, Names);
	}
	return Out;
}

// The cheapest equal form of a body, its variables as leaves of their own, under the caller's rewrites.
FMcpTerm SimplifyBody(const FMcpTerm& Body, const FMcpLibOptions& Options, const FMcpNodeCost& Cost)
{
	if (Options.BodyRules.Num() == 0)
	{
		return Body;
	}
	FMcpEGraph Small(Options.BodyAnalysis);
	const FMcpEClassId Root = Small.AddTerm(Body);
	FMcpRunnerLimits Limits;
	Limits.MaxIterations = 6;
	Limits.MaxNodes = 2000;
	Limits.MaxSeconds = 0.05; // a body is a few nodes: what a few rounds do not find is not worth the time per candidate
	McpRunEqualitySaturation(Small, Options.BodyRules, Limits);
	const FMcpExtraction Best = McpExtract(Small, {Root}, Cost, EMcpExtractMode::Tree);
	return Best.bOk && Best.Terms.Num() == 1 && TermCost(Best.Terms[0], Cost, Small) < TermCost(Body, Cost, Small) ? Best.Terms[0] : Body;
}

} // namespace

double TermCost(const FMcpTerm& Term, const FMcpNodeCost& Cost, const FMcpEGraph& Graph)
{
	FMcpENode Node;
	Node.Op = Term.Op;
	Node.Value = Term.Value;
	Node.Atom = Term.Atom;
	double Total = IsVar(Term) ? 0.0 : FMath::Max(0.0, Cost(Graph, Node));
	for (const FMcpTerm& Child : Term.Children)
	{
		Total += TermCost(Child, Cost, Graph);
	}
	return Total;
}

FMcpTerm Canonical(const FMcpTerm& Pattern, int32& OutArity, TArray<FName>* OutNames)
{
	TMap<FName, FName> Names;
	FMcpTerm Out = Rename(Pattern, Names);
	OutArity = Names.Num();
	if (OutNames)
	{
		OutNames->SetNum(Names.Num());
		for (const TPair<FName, FName>& Pair : Names)
		{
			(*OutNames)[FCString::Atoi(*Pair.Value.ToString().Mid(2))] = Pair.Key;
		}
	}
	return Out;
}

TSet<FMcpEClassId> Reachable(const FMcpEGraph& Graph, TConstArrayView<FMcpEClassId> Roots)
{
	TSet<FMcpEClassId> Seen;
	TArray<FMcpEClassId> Todo;
	for (FMcpEClassId Root : Roots)
	{
		Todo.Add(Graph.Find(Root));
	}
	while (Todo.Num() > 0)
	{
		const FMcpEClassId Class = Todo.Pop();
		if (Seen.Contains(Class))
		{
			continue;
		}
		Seen.Add(Class);
		for (const FMcpENode& Node : Graph.Class(Class).Nodes)
		{
			for (FMcpEClassId Child : Node.Children)
			{
				Todo.Add(Graph.Find(Child));
			}
		}
	}
	return Seen;
}
} // namespace McpEGraphBabbleDetail

bool McpIsLibraryOp(FName Op)
{
	return Op.ToString().StartsWith(TEXT("Lib:"));
}

FMcpTerm McpLibInline(const FMcpTerm& Body, TConstArrayView<FMcpTerm> Arguments)
{
	if (McpEGraphBabbleDetail::IsVar(Body))
	{
		const int32 Index = FCString::Atoi(*Body.Atom.ToString().Mid(2));
		return Arguments.IsValidIndex(Index) ? Arguments[Index] : Body;
	}
	FMcpTerm Out = Body;
	for (FMcpTerm& Child : Out.Children)
	{
		Child = McpLibInline(Child, Arguments);
	}
	return Out;
}

FMcpLibResult McpLearnLibrary(FMcpEGraph& Graph, TConstArrayView<FMcpEClassId> Roots, const FMcpLibOptions& Options)
{
	using namespace McpEGraphBabbleDetail;
	const double Began = FPlatformTime::Seconds();
	FMcpLibResult Result;
	const FMcpNodeCost Base = Options.Cost ? Options.Cost : McpAstSizeCost();
	Graph.Rebuild();
	const TSet<FMcpEClassId> Classes = Reachable(Graph, Roots);
	TArray<FCandidate> Found = AntiUnify(Graph, Classes, Options, Result.PairsTried);
	double Mark = FPlatformTime::Seconds();
	Result.AntiUnifySeconds = Mark - Began;

	// The pairs a pattern came from are its sites already, with their inputs (babble reads matches off anti-unification
	// the same way). The best candidates by that saving are also e-matched, for sites no pair reached, under a step
	// budget per class: a large pattern over classes of many nodes backtracks through their product.
	Found.StableSort([](const FCandidate& A, const FCandidate& B) { return A.Saving > B.Saving; });
	Found.SetNum(FMath::Min(Found.Num(), Options.MaxCandidates * 4));
	TArray<FCandidate> Kept;
	for (FCandidate& Candidate : Found)
	{
		const FMcpPattern Pattern(Candidate.Body);
		for (FMcpEClassId Class : Graph.ClassesWithOp(Pattern.RootOp()))
		{
			TArray<FMcpSubst> Substs;
			if (Classes.Contains(Graph.Find(Class)) && !Candidate.Sites.Contains(Graph.Find(Class)))
			{
				Pattern.MatchClass(Graph, Class, Substs, 1, Options.MatchSteps);
			}
			if (Substs.Num() > 0)
			{
				Candidate.Sites.Add(Graph.Find(Class), MoveTemp(Substs[0]));
			}
		}
		Candidate.Uses = Candidate.Sites.Num();
		Candidate.Saving = Candidate.Uses * (Candidate.Size - 1.0) - Candidate.Size;
		if (Candidate.Uses >= Options.MinUses && Candidate.Saving > 0.0)
		{
			Kept.Add(MoveTemp(Candidate));
		}
	}
	TArray<int32> Order;
	for (int32 Index = 0; Index < Kept.Num(); ++Index)
	{
		Order.Add(Index);
	}
	Order.StableSort([&Kept](int32 A, int32 B) { return Kept[A].Saving > Kept[B].Saving; });
	Order.SetNum(FMath::Min(Order.Num(), Options.MaxCandidates * 2)); // some lose their constant when simplified

	// Application nodes, joined to every class each candidate matches.
	TMap<FName, int32> LibOf;
	TArray<double> Defs;
	TArray<int32> Uses;
	for (int32 Index : Order)
	{
		// Simplified, a body may lose the constant that made it worth naming ((x * -1) * -1 is x).
		if (Result.Libraries.Num() >= Options.MaxCandidates)
		{
			break;
		}
		// It may also lose a variable ((x1 * 0) + x0 is x0) or meet them in another order: renamed again, ?xN of the
		// simplified body is Inputs[N] of the anti-unified one, and only those are applied.
		TArray<FName> Inputs;
		int32 Arity = 0;
		FMcpTerm Body = Canonical(SimplifyBody(Kept[Index].Body, Options, Base), Arity, &Inputs);
		if (ConcreteLeaves(Body) < Options.MinConcreteLeaves)
		{
			continue;
		}
		FMcpLibrary& Library = Result.Libraries.AddDefaulted_GetRef();
		Library.Op = FName(*FString::Printf(TEXT("Lib:%d"), Result.Libraries.Num() - 1));
		Library.Body = MoveTemp(Body);
		Library.Arity = Arity;
		Library.BodyCost = TermCost(Library.Body, Base, Graph);
		LibOf.Add(Library.Op, Result.Libraries.Num() - 1);
		Defs.Add(Library.BodyCost);
		Uses.Add(Kept[Index].Uses);
		for (const TPair<FMcpEClassId, FMcpSubst>& Site : Kept[Index].Sites)
		{
			TArray<FMcpEClassId> Arguments;
			for (const FName& Input : Inputs)
			{
				Arguments.Add(Site.Value.Get(Input));
			}
			Graph.Union(Site.Key, Graph.AddOp(Library.Op, Arguments), TEXT("library"));
		}
	}
	Result.Candidates = Result.Libraries.Num();
	Graph.Rebuild();
	Result.MatchSeconds = FPlatformTime::Seconds() - Mark;
	Mark = FPlatformTime::Seconds();

	// The libraries beam extraction keeps, and the corpus with only their applications allowed.
	TArray<int32> Chosen = BeamSelect(Graph, Roots, Reachable(Graph, Roots), LibOf, Defs, Uses, Options);
	Result.BeamSeconds = FPlatformTime::Seconds() - Mark;
	if (!Finish(Graph, Roots, LibOf, Chosen, Base, Options, Result))
	{
		return Result;
	}
	Result.bOk = true;
	Result.Seconds = FPlatformTime::Seconds() - Began;
	return Result;
}
