// Copyright (c) 2025 EngineWire Contributors

#include "McpEGraph.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

#include <limits>

namespace McpEGraphTestDetail
{
FMcpTerm Parse(FAutomationTestBase& Test, const TCHAR* Text)
{
	FMcpTerm Term;
	FString Error;
	Test.TestTrue(FString::Printf(TEXT("%s parses (%s)"), Text, *Error), FMcpTerm::Parse(Text, Term, Error));
	return Term;
}

// egg's arithmetic test rules (tests/math.rs, the subset its README walks through).
TArray<FMcpRewrite> Arithmetic()
{
	TArray<FMcpRewrite> Rules;
	Rules.Add(FMcpRewrite::Pattern(TEXT("commute-add"), TEXT("(+ ?a ?b)"), TEXT("(+ ?b ?a)")));
	Rules.Add(FMcpRewrite::Pattern(TEXT("commute-mul"), TEXT("(* ?a ?b)"), TEXT("(* ?b ?a)")));
	Rules.Add(FMcpRewrite::Pattern(TEXT("add-0"), TEXT("(+ ?a 0)"), TEXT("?a")));
	Rules.Add(FMcpRewrite::Pattern(TEXT("mul-0"), TEXT("(* ?a 0)"), TEXT("0")));
	Rules.Add(FMcpRewrite::Pattern(TEXT("mul-1"), TEXT("(* ?a 1)"), TEXT("?a")));
	Rules.Append(FMcpRewrite::Both(TEXT("mul-shift"), TEXT("(* ?x 2)"), TEXT("(<< ?x 1)")));
	Rules.Add(FMcpRewrite::Pattern(TEXT("reassoc-div"), TEXT("(/ (* ?x ?y) ?z)"), TEXT("(* ?x (/ ?y ?z))")));
	Rules.Add(FMcpRewrite::Pattern(TEXT("div-self"), TEXT("(/ ?x ?x)"), TEXT("1")));
	return Rules;
}
} // namespace McpEGraphTestDetail

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpEGraphTermTest, "EngineWire.Core.EGraph.Terms",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Terms read and print back; numbers keep every bit; symbols with spaces are quoted.
bool FMcpEGraphTermTest::RunTest(const FString& Parameters)
{
	using namespace McpEGraphTestDetail;
	const FMcpTerm Term = Parse(*this, TEXT("(Translate (Vec 1 2.5 -3) (Mesh \"SM Rock\"))"));
	TestEqual(TEXT("prints back"), Term.ToString(), FString(TEXT("(Translate (Vec 1 2.5 -3) (Mesh \"SM Rock\"))")));
	TestEqual(TEXT("size"), Term.Size(), 7);
	TestTrue(TEXT("a number leaf"), Term.Children[0].Children[1].IsNum() && Term.Children[0].Children[1].Value == 2.5);
	const FMcpTerm Third = FMcpTerm::Num(1.0 / 3.0);
	FMcpTerm Back;
	FString Error;
	TestTrue(TEXT("a third reads back exactly"), FMcpTerm::Parse(Third.ToString(), Back, Error) && Back.Value == 1.0 / 3.0);
	TestFalse(TEXT("an unclosed term is refused"), FMcpTerm::Parse(TEXT("(Add 1"), Back, Error));
	TestFalse(TEXT("trailing text is refused"), FMcpTerm::Parse(TEXT("(Add 1 2) 3"), Back, Error));
	TestTrue(TEXT("a quoted number stays a symbol"), FMcpTerm::Parse(TEXT("\"12\""), Back, Error) && Back.IsSym());
	// The printer and the reader agree on what a number is: a symbol spelled with an exponent keeps its quotes, and a
	// value with no digits has a spelling of its own.
	const FMcpTerm Exponent = FMcpTerm::Sym(TEXT("1e5"));
	TestTrue(FString::Printf(TEXT("a symbol 1e5 reads back as a symbol (%s)"), *Exponent.ToString()), FMcpTerm::Parse(Exponent.ToString(), Back, Error) && Back == Exponent);
	const FMcpTerm Named = FMcpTerm::Sym(TEXT("inf"));
	TestTrue(FString::Printf(TEXT("a symbol inf reads back as a symbol (%s)"), *Named.ToString()), FMcpTerm::Parse(Named.ToString(), Back, Error) && Back == Named);
	for (const double Value : {std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity()})
	{
		const FMcpTerm Infinite = FMcpTerm::Num(Value);
		TestTrue(FString::Printf(TEXT("%s reads back as the same number"), *Infinite.ToString()), FMcpTerm::Parse(Infinite.ToString(), Back, Error) && Back == Infinite);
	}
	const FMcpTerm NaN = FMcpTerm::Num(std::numeric_limits<double>::quiet_NaN());
	TestTrue(FString::Printf(TEXT("%s reads back as a NaN"), *NaN.ToString()), FMcpTerm::Parse(NaN.ToString(), Back, Error) && Back.IsNum() && FMath::IsNaN(Back.Value));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpEGraphCongruenceTest, "EngineWire.Core.EGraph.Congruence",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Hash-consing shares equal terms; a union of a and b makes f(a) and f(b) one class after a rebuild, and the
// explanation names the union and the congruence it caused.
bool FMcpEGraphCongruenceTest::RunTest(const FString& Parameters)
{
	using namespace McpEGraphTestDetail;
	FMcpEGraph Graph;
	const FMcpEClassId Fa = Graph.AddTerm(Parse(*this, TEXT("(f (g a))")));
	const FMcpEClassId Fb = Graph.AddTerm(Parse(*this, TEXT("(f (g b))")));
	TestEqual(TEXT("an equal term is the same class"), Graph.AddTerm(Parse(*this, TEXT("(f (g a))"))), Fa);
	TestFalse(TEXT("different before the union"), Graph.Equivalent(Fa, Fb));
	const FMcpEClassId A = Graph.AddSym(TEXT("a"));
	const FMcpEClassId B = Graph.AddSym(TEXT("b"));
	Graph.Union(A, B, TEXT("a-is-b"));
	TestTrue(TEXT("rebuild finds the congruences"), Graph.Rebuild() >= 2);
	TestTrue(TEXT("f(g(a)) = f(g(b))"), Graph.Equivalent(Fa, Fb));
	TestEqual(TEXT("six nodes in three classes"), Graph.NumClasses(), 3);
	TestEqual(TEXT("f(g(a)) = f(g(b)) because a = b, through two congruences"), Graph.Explain(Fa, Fb), TArray<FName>{FName(TEXT("a-is-b"))});
	TestEqual(TEXT("the explanation of a = b is the union"), Graph.Explain(A, B), TArray<FName>{FName(TEXT("a-is-b"))});
	TestTrue(TEXT("unequal classes have no explanation"), Graph.Explain(A, Graph.AddSym(TEXT("c"))).Num() == 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpEGraphSaturationTest, "EngineWire.Core.EGraph.Saturation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// egg's README example: (/ (* a 2) 2) simplifies to a, which only a non-destructive rewriter finds: rewriting (* a 2)
// to (<< a 1) first would hide the (* ?x ?y) the division rule needs. The runner saturates, the extractor picks a.
bool FMcpEGraphSaturationTest::RunTest(const FString& Parameters)
{
	using namespace McpEGraphTestDetail;
	FMcpEGraph Graph;
	Graph.SetExplanations(true);
	const FMcpEClassId Root = Graph.AddTerm(Parse(*this, TEXT("(/ (* a 2) 2)")));
	const FMcpEClassId A = Graph.LookupTerm(Parse(*this, TEXT("a")));
	const TArray<FMcpRewrite> Rules = Arithmetic();
	// These rules never saturate (a = a * 1 puts a class inside itself, and division keeps finding new quotients),
	// as in egg: the runner stops at its limit and the extraction is still a.
	const FMcpRunReport Report = McpRunEqualitySaturation(Graph, Rules);
	TestTrue(TEXT("stops"), Report.Iterations > 0);
	const FMcpExtraction Best = McpExtract(Graph, {Root}, McpAstSizeCost());
	TestTrue(TEXT("extracts"), Best.bOk && Best.Terms.Num() == 1);
	TestEqual(TEXT("(/ (* a 2) 2) is a"), Best.Terms.Num() == 1 ? Best.Terms[0].ToString() : FString(), FString(TEXT("a")));
	TestTrue(TEXT("the rules that did it are named"), Report.Applied.Contains(TEXT("reassoc-div")) && Report.Applied.Contains(TEXT("div-self")));
	const TArray<FName> Why = Graph.Explain(Root, A);
	TArray<FString> Names;
	for (const FName& Name : Why)
	{
		Names.Add(Name.ToString());
	}
	TestTrue(FString::Printf(TEXT("the explanation runs through the rules (%s)"), *FString::Join(Names, TEXT(", "))), Why.Contains(TEXT("reassoc-div")) && Why.Contains(TEXT("div-self")));

	// Pattern matching sees through unions: one match per distinct binding, a repeated variable compares classes.
	FMcpEGraph Small;
	const FMcpEClassId Sum = Small.AddTerm(Parse(*this, TEXT("(+ x x)")));
	Small.AddTerm(Parse(*this, TEXT("(+ x y)")));
	TArray<FMcpSubst> Found;
	FMcpPattern(TEXT("(+ ?a ?a)")).MatchClass(Small, Sum, Found);
	TestEqual(TEXT("(+ ?a ?a) matches (+ x x) once"), Found.Num(), 1);
	Found.Reset();
	FMcpPattern(TEXT("(+ ?a ?a)")).MatchClass(Small, Small.LookupTerm(Parse(*this, TEXT("(+ x y)"))), Found);
	TestEqual(TEXT("(+ ?a ?a) does not match (+ x y)"), Found.Num(), 0);
	Small.Union(Small.AddSym(TEXT("x")), Small.AddSym(TEXT("y")));
	Small.Rebuild();
	TestTrue(TEXT("x = y makes the two sums one class"), Small.Equivalent(Sum, Small.LookupTerm(Parse(*this, TEXT("(+ x y)")))));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpEGraphLimitsTest, "EngineWire.Core.EGraph.Limits",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Associativity and commutativity over a long sum never saturate in reasonable size: the runner stops at its node
// limit and says so; the backoff scheduler bans the rule that floods so the cheap rule still runs.
bool FMcpEGraphLimitsTest::RunTest(const FString& Parameters)
{
	using namespace McpEGraphTestDetail;
	FMcpEGraph Graph;
	const FMcpEClassId Root = Graph.AddTerm(Parse(*this, TEXT("(+ a (+ b (+ c (+ d (+ e (+ f (+ g (+ h 0))))))))")));
	TArray<FMcpRewrite> Rules;
	Rules.Add(FMcpRewrite::Pattern(TEXT("commute"), TEXT("(+ ?a ?b)"), TEXT("(+ ?b ?a)")));
	Rules.Append(FMcpRewrite::Both(TEXT("assoc"), TEXT("(+ ?a (+ ?b ?c))"), TEXT("(+ (+ ?a ?b) ?c)")));
	Rules.Add(FMcpRewrite::Pattern(TEXT("add-0"), TEXT("(+ ?a 0)"), TEXT("?a")));
	FMcpRunnerLimits Limits;
	Limits.MaxNodes = 3000;
	Limits.MatchLimit = 200;
	const FMcpRunReport Report = McpRunEqualitySaturation(Graph, Rules, Limits);
	TestTrue(FString::Printf(TEXT("stops at a limit (%s, %d nodes)"), *Report.StopText(), Report.Nodes), Report.Stop != EMcpStopReason::Saturated);
	TestTrue(TEXT("the zero is gone"), Report.Applied.Contains(TEXT("add-0")));
	const FMcpExtraction Best = McpExtract(Graph, {Root}, McpAstSizeCost());
	TestEqual(TEXT("eight leaves and seven sums"), Best.Terms.Num() == 1 ? Best.Terms[0].Size() : 0, 15);

	// A round that passes twice the node limit applies no later rule: wrap takes the graph from 8 nodes to 24 (over
	// 2 x 10), so mark, after it, makes nothing, and the next round stops at the limit.
	FMcpEGraph Grown;
	for (const TCHAR* Text : {TEXT("(f a)"), TEXT("(f b)"), TEXT("(f c)"), TEXT("(f d)")})
	{
		Grown.AddTerm(Parse(*this, Text));
	}
	const TArray<FMcpRewrite> Growing = {FMcpRewrite::Pattern(TEXT("wrap"), TEXT("(f ?a)"), TEXT("(g (g (g (g ?a))))")),
		FMcpRewrite::Pattern(TEXT("mark"), TEXT("(f ?a)"), TEXT("(k ?a)"))};
	FMcpRunnerLimits Tight;
	Tight.MaxNodes = 10;
	const FMcpRunReport Over = McpRunEqualitySaturation(Grown, Growing, Tight);
	TestTrue(FString::Printf(TEXT("wrap grows the graph (%d nodes)"), Over.Nodes), Over.Applied.Contains(TEXT("wrap")) && Over.Nodes > 20);
	TestFalse(TEXT("no rule after it applies once the round is over twice the limit"), Over.Applied.Contains(TEXT("mark")));
	TestTrue(FString::Printf(TEXT("and the run stops at the node limit (%s)"), *Over.StopText()), Over.Stop == EMcpStopReason::NodeLimit);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpEGraphExtractTest, "EngineWire.Core.EGraph.Extract",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Tree cost pays a shared subterm per use, DAG cost once. R is (A s s) or (B t u) with s = (Big x), t = (M x),
// u = (N x): by tree A costs 1 + 2 * 11 = 23 and B 1 + 7 + 7 = 15; as a DAG A costs 1 + 10 + 1 = 12 and B 14. The
// tree extractor picks B, both DAG extractors pick A, and the exact one proves it optimal.
bool FMcpEGraphExtractTest::RunTest(const FString& Parameters)
{
	using namespace McpEGraphTestDetail;
	FMcpEGraph Graph;
	const FMcpEClassId Ra = Graph.AddTerm(Parse(*this, TEXT("(A (Big x) (Big x))")));
	const FMcpEClassId Rb = Graph.AddTerm(Parse(*this, TEXT("(B (M x) (N x))")));
	Graph.Union(Ra, Rb);
	Graph.Rebuild();
	const FMcpNodeCost Cost = [](const FMcpEGraph&, const FMcpENode& Node)
	{
		return Node.Op == TEXT("Big") ? 10.0 : Node.Op == TEXT("M") || Node.Op == TEXT("N") ? 6.0 : 1.0;
	};
	const FMcpExtraction Tree = McpExtract(Graph, {Ra}, Cost, EMcpExtractMode::Tree);
	const FMcpExtraction Greedy = McpExtract(Graph, {Ra}, Cost, EMcpExtractMode::GreedyDag);
	const FMcpExtraction Exact = McpExtract(Graph, {Ra}, Cost, EMcpExtractMode::ExactDag);
	TestEqual(TEXT("tree picks B"), Tree.Terms.Num() ? Tree.Terms[0].Op : NAME_None, FName(TEXT("B")));
	TestEqual(TEXT("tree cost 15"), Tree.Cost, 15.0);
	TestEqual(TEXT("greedy DAG picks A"), Greedy.Terms.Num() ? Greedy.Terms[0].Op : NAME_None, FName(TEXT("A")));
	TestEqual(TEXT("greedy DAG cost 12"), Greedy.Cost, 12.0);
	TestTrue(FString::Printf(TEXT("exact DAG picks A and proves it (%s)"), *Exact.Error), Exact.bOk && Exact.bOptimal && Exact.Terms.Num() && Exact.Terms[0].Op == TEXT("A"));
	TestEqual(TEXT("exact DAG cost 12"), Exact.Cost, 12.0);
	TestEqual(TEXT("the DAG cost of the tree choice"), Tree.DagCost, 14.0);
	TestEqual(TEXT("DAG cost of terms"), McpDagCost(Graph, Exact.Terms, Cost), 12.0);

	// A class whose only node depends on itself has no term; one with a way out extracts the way out.
	FMcpEGraph Loop;
	const FMcpEClassId X = Loop.AddSym(TEXT("x"));
	const FMcpEClassId Fx = Loop.AddOp(TEXT("f"), {X});
	Loop.Union(X, Fx);
	Loop.Rebuild();
	const FMcpExtraction Out = McpExtract(Loop, {Fx}, McpAstSizeCost(), EMcpExtractMode::ExactDag);
	TestEqual(TEXT("x = f(x) extracts x"), Out.Terms.Num() ? Out.Terms[0].ToString() : FString(), FString(TEXT("x")));

	// (+ d d) 24 times over unfolds to 2^25 nodes: the choice stands, no term is built, and the extraction says so.
	FMcpEGraph Deep;
	FMcpEClassId Doubled = Deep.AddSym(TEXT("d"));
	for (int32 Level = 0; Level < 24; ++Level)
	{
		Doubled = Deep.AddOp(TEXT("+"), {Doubled, Doubled});
	}
	Deep.Rebuild();
	const FMcpExtraction Unfolded = McpExtract(Deep, {Doubled}, McpAstSizeCost(), EMcpExtractMode::GreedyDag);
	TestTrue(TEXT("a term too large to unfold still extracts"), Unfolded.bOk && Unfolded.Choice.Num() == 25 && Unfolded.DagCost == 25.0);
	TestTrue(FString::Printf(TEXT("with no terms, flagged and explained (%s)"), *Unfolded.Error), Unfolded.bTermsTruncated && Unfolded.Terms.Num() == 0 && !Unfolded.Error.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpEGraphCustomRuleTest, "EngineWire.Core.EGraph.CustomRules",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A dynamic rule computes its right-hand side (folding (+ 2 3) into 5 from the class constants), and a custom
// searcher sees the whole graph (here: every pair of Num leaves summing to 10 gets a Pair node).
bool FMcpEGraphCustomRuleTest::RunTest(const FString& Parameters)
{
	using namespace McpEGraphTestDetail;
	FMcpEGraph Graph;
	const FMcpEClassId Root = Graph.AddTerm(Parse(*this, TEXT("(* (+ 2 3) y)")));
	TArray<FMcpRewrite> Rules;
	Rules.Add(FMcpRewrite::Dynamic(TEXT("fold-add"), TEXT("(+ ?a ?b)"), [](FMcpEGraph& G, FMcpEClassId, const FMcpSubst& S)
	{
		const FMcpEClassData& A = G.Data(S[TEXT("?a")]);
		const FMcpEClassData& B = G.Data(S[TEXT("?b")]);
		return A.bConst && B.bConst ? G.AddNum(A.Const[0] + B.Const[0]) : INDEX_NONE;
	}));
	Rules.Add(FMcpRewrite::Custom(TEXT("pairs-of-ten"),
		[](const FMcpEGraph& G, TArray<FMcpMatch>& Out, int32 Limit)
		{
			const TArray<FMcpEClassId>& Nums = G.ClassesWithOp(FMcpTerm::NumOp());
			for (const FMcpEClassId A : Nums)
			{
				for (const FMcpEClassId B : Nums)
				{
					if (A < B && G.Data(A).Const[0] + G.Data(B).Const[0] == 10.0 && Out.Num() < Limit)
					{
						FMcpMatch& Match = Out.AddDefaulted_GetRef();
						Match.Class = A;
						Match.Subst.Set(TEXT("?b"), B);
					}
				}
			}
		},
		[](FMcpEGraph& G, const FMcpMatch& Match)
		{
			const FMcpEClassId Pair = G.AddOp(TEXT("Pair"), {Match.Class, Match.Subst[TEXT("?b")]});
			return G.Union(Pair, G.AddSym(TEXT("ten"))) ? 1 : 0;
		}));
	Graph.AddNum(7.0);
	const FMcpRunReport Report = McpRunEqualitySaturation(Graph, Rules);
	TestEqual(TEXT("saturates"), Report.StopText(), FString(TEXT("saturated")));
	const FMcpExtraction Best = McpExtract(Graph, {Root}, McpAstSizeCost());
	TestEqual(TEXT("(* (+ 2 3) y) is (* 5 y)"), Best.Terms.Num() ? Best.Terms[0].ToString() : FString(), FString(TEXT("(* 5 y)")));
	TestTrue(TEXT("3 + 7 = 10 was found"), Graph.LookupTerm(Parse(*this, TEXT("(Pair 3 7)"))) != INDEX_NONE);
	return true;
}
#endif
