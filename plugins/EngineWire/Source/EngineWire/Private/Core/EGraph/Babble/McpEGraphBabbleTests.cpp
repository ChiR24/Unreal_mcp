// Copyright (c) 2025 EngineWire Contributors

#include "McpEGraphBabble.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpEGraphBabbleTest, "EngineWire.Core.EGraph.Babble",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A corpus that repeats (x + 0.5) * 2, once only in a commuted form, learns that abstraction and uses it in all four
// places (its input is the number inside (in n), which moves the (in) node into the body too); a repeated input is one
// variable; the rewritten corpus is smaller with the definition counted, and inlining
// each application gives back a term of the same class.
bool FMcpEGraphBabbleTest::RunTest(const FString& Parameters)
{
	auto Parse = [this](const TCHAR* Text)
	{
		FMcpTerm Term;
		FString Error;
		TestTrue(FString::Printf(TEXT("%s parses"), Text), FMcpTerm::Parse(Text, Term, Error));
		return Term;
	};
	FMcpEGraph Graph;
	const TCHAR* Corpus[] = {
		TEXT("(+ (* (+ (in 1) 0.5) 2) (in 9))"),
		TEXT("(* (+ (in 2) 0.5) 2)"),
		TEXT("(- (* (+ (in 3) 0.5) 2) (in 8))"),
		TEXT("(* 2 (+ 0.5 (in 4)))"),
		TEXT("(sin (+ (* (in 5) (in 5)) 1))"),
		TEXT("(cos (+ (* (in 6) (in 6)) 1))"),
		TEXT("(tan (+ (* (in 7) (in 7)) 1))"),
	};
	TArray<FMcpEClassId> Roots;
	for (const TCHAR* Text : Corpus)
	{
		Roots.Add(Graph.AddTerm(Parse(Text)));
	}
	const TArray<FMcpRewrite> Rules = {FMcpRewrite::Pattern(TEXT("commute-add"), TEXT("(+ ?a ?b)"), TEXT("(+ ?b ?a)")),
		FMcpRewrite::Pattern(TEXT("commute-mul"), TEXT("(* ?a ?b)"), TEXT("(* ?b ?a)"))};
	McpRunEqualitySaturation(Graph, Rules);
	const FMcpLibResult Learned = McpLearnLibrary(Graph, Roots);
	if (!TestTrue(FString::Printf(TEXT("learns (%s)"), *Learned.Error), Learned.bOk))
	{
		return false;
	}
	const FMcpLibrary* Affine = Learned.Libraries.FindByPredicate([](const FMcpLibrary& L) { return L.Arity == 1 && L.Uses == 4 && L.Body.ToString().Contains(TEXT("0.5")); });
	TestNotNull(TEXT("(x + 0.5) * 2 in every one of its four places, the commuted one too"), Affine);
	const FMcpLibrary* Square = Learned.Libraries.FindByPredicate([](const FMcpLibrary& L) { return L.Uses == 3 && L.Body.ToString().Contains(TEXT("(+ (*")); });
	TestTrue(TEXT("x * x + 1 takes one variable"), Square && Square->Arity == 1);
	TestTrue(FString::Printf(TEXT("the corpus shrinks (%.0f to %.0f, %d pairs, %d candidates)"), Learned.CostBefore, Learned.CostAfter, Learned.PairsTried, Learned.Candidates), Learned.CostAfter < Learned.CostBefore);
	// Inlined, each rewritten root is again a term of its class.
	TFunction<FMcpTerm(const FMcpTerm&)> Inline = [&](const FMcpTerm& Term) -> FMcpTerm
	{
		FMcpTerm Out = Term;
		for (FMcpTerm& Child : Out.Children)
		{
			Child = Inline(Child);
		}
		const FMcpLibrary* Lib = Learned.Libraries.FindByPredicate([&Out](const FMcpLibrary& L) { return L.Op == Out.Op; });
		return Lib ? McpLibInline(Lib->Body, Out.Children) : Out;
	};
	for (int32 Index = 0; Index < Roots.Num(); ++Index)
	{
		const FMcpEClassId Back = Graph.LookupTerm(Inline(Learned.Rewritten[Index]));
		TestTrue(FString::Printf(TEXT("root %d inlines to its own class"), Index), Back != INDEX_NONE && Graph.Equivalent(Back, Roots[Index]));
	}

	// A body its rules simplify takes only the variables left in it, renamed in order: sin((in a) + (in b) * 0) is
	// sin(in a), one input, applied to a's number alone.
	FMcpEGraph Dead;
	TArray<FMcpEClassId> DeadRoots;
	for (const TCHAR* Text : {TEXT("(sin (+ (in 1) (* (in 11) 0)))"), TEXT("(sin (+ (in 2) (* (in 12) 0)))"), TEXT("(sin (+ (in 3) (* (in 13) 0)))")})
	{
		DeadRoots.Add(Dead.AddTerm(Parse(Text)));
	}
	FMcpLibOptions Simplifying;
	Simplifying.BodyRules = {FMcpRewrite::Pattern(TEXT("mul-0"), TEXT("(* ?a 0)"), TEXT("0")), FMcpRewrite::Pattern(TEXT("add-0"), TEXT("(+ ?a 0)"), TEXT("?a"))};
	const FMcpLibResult Simplified = McpLearnLibrary(Dead, DeadRoots, Simplifying);
	const FMcpLibrary* Sine = Simplified.Libraries.FindByPredicate([](const FMcpLibrary& L) { return L.Body.ToString() == TEXT("(sin (in ?x0))"); });
	TestTrue(FString::Printf(TEXT("the simplified body takes one input (%s)"), *Simplified.Error), Simplified.bOk && Sine && Sine->Arity == 1);
	for (const FMcpLibrary& Library : Simplified.Libraries)
	{
		TSet<FName> Vars;
		TFunction<void(const FMcpTerm&)> Collect = [&Vars, &Collect](const FMcpTerm& Term)
		{
			if (Term.IsSym() && Term.Atom.ToString().StartsWith(TEXT("?")))
			{
				Vars.Add(Term.Atom);
			}
			for (const FMcpTerm& Child : Term.Children)
			{
				Collect(Child);
			}
		};
		Collect(Library.Body);
		bool bInOrder = Vars.Num() == Library.Arity;
		for (int32 Var = 0; Var < Library.Arity; ++Var)
		{
			bInOrder &= Vars.Contains(FName(*FString::Printf(TEXT("?x%d"), Var)));
		}
		TestTrue(FString::Printf(TEXT("%s takes ?x0 to ?x%d, each used"), *Library.Body.ToString(), Library.Arity - 1), bInOrder);
		for (const FMcpEClassId Site : Dead.ClassesWithOp(Library.Op))
		{
			for (const FMcpENode& Node : Dead.Class(Dead.Find(Site)).Nodes)
			{
				TestTrue(TEXT("and its applications pass that many inputs"), Node.Op != Library.Op || Node.Children.Num() == Library.Arity);
			}
		}
	}

	// Two roots that share (+ (* d 3) (* d 3)) 20 times over unfold to millions of nodes, past what the extraction
	// builds as terms: costs and uses come from the choice, so learning still finishes, the corpus's tree cost is
	// counted in full. The rewritten terms are built when the library folds the sharing away (each application takes
	// its input once), and said to be cut when they are not; never half built.
	FMcpEGraph Deep;
	FMcpEClassId Shared = Deep.AddSym(TEXT("d"));
	for (int32 Level = 0; Level < 20; ++Level)
	{
		const FMcpEClassId Scaled = Deep.AddOp(TEXT("*"), {Shared, Deep.AddNum(3.0)});
		Shared = Deep.AddOp(TEXT("+"), {Scaled, Scaled});
	}
	const TArray<FMcpEClassId> DeepRoots = {Deep.AddOp(TEXT("sin"), {Shared}), Deep.AddOp(TEXT("cos"), {Shared})};
	Deep.Rebuild();
	const FMcpLibResult Wide = McpLearnLibrary(Deep, DeepRoots);
	TestTrue(FString::Printf(TEXT("learns over a corpus too large to unfold (%s)"), *Wide.Error), Wide.bOk);
	TestTrue(FString::Printf(TEXT("its tree cost counts every unfolded node (%.0f)"), Wide.CostBefore), Wide.CostBefore > 1000000.0);
	TestTrue(FString::Printf(TEXT("the rewritten terms are all built or said to be cut (%d built)"), Wide.Rewritten.Num()),
		Wide.bRewrittenTruncated ? Wide.Rewritten.Num() == 0 : Wide.Rewritten.Num() == DeepRoots.Num());
	return true;
}
#endif
