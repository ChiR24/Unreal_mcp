// Copyright (c) 2025 EngineWire Contributors

#include "Foundation/Datalog/McpDatalog.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDatalogBudgetTest, "EngineWire.Foundation.DatalogBudget",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpDatalogBudgetTest
{
// Steps, derived facts and characters of new text: small, so each runaway stops at once.
McpDatalog::FEngine::FBudget Tight()
{
	McpDatalog::FEngine::FBudget Budget;
	Budget.Steps = 2000000;
	Budget.Derived = 20000;
	Budget.Text = 100000;
	return Budget;
}

// Loads Program (Soufflé's syntax) under the tight budget and derives from Facts: the error, empty when it finished.
FString Derive(FAutomationTestBase& Test, McpDatalog::FEngine& Engine, const TCHAR* Program, const McpDatalog::FFactSet& Facts = McpDatalog::FFactSet())
{
	const FString LoadError = Engine.LoadSouffle(Program);
	Test.TestTrue(FString::Printf(TEXT("the program loads (%s)"), *LoadError), LoadError.IsEmpty());
	Engine.SetBudget(Tight());
	FString Error;
	const bool bFinished = Engine.Reset(Facts, Error);
	Test.TestTrue(TEXT("Reset answers false exactly when the evaluation stopped"), bFinished == Engine.Stopped().IsEmpty());
	Test.TestEqual(TEXT("its error is why"), Error, Engine.Stopped());
	return Error;
}
} // namespace McpDatalogBudgetTest

bool FMcpDatalogBudgetTest::RunTest(const FString&)
{
	using namespace McpDatalog;
	using namespace McpDatalogBudgetTest;

	FEngine Counter;
	const FString Runaway = Derive(*this, Counter, TEXT(".decl c(x: number)\n.output c\nc(0).\nc(x + 1) :- c(x)."));
	TestTrue(FString::Printf(TEXT("a rule that counts up without end stops past its steps (%s)"), *Runaway),
		Runaway.Contains(TEXT("budget of 2000000 steps")));
	TestTrue(TEXT("having derived only what it reached"), Counter.Rows(TEXT("c")).Num() < 20000);
	FEngine Bounded;
	TestEqual(TEXT("a recursion its rule bounds finishes under the same budget"),
		Derive(*this, Bounded, TEXT(".decl d(x: number)\n.output d\nd(0).\nd(x + 1) :- d(x), x < 999.")), FString());
	TestEqual(TEXT("with every fact"), Bounded.Rows(TEXT("d")).Num(), 1000);

	FFactSet Points;
	for (int32 Index = 0; Index < 400; ++Index)
	{
		Points.Add(TEXT("p"), {FValue::Number(Index)});
	}
	FEngine Pairs;
	const FString Joined = Derive(*this, Pairs, TEXT(".decl p(x: number)\n.decl pair(a: number, b: number)\n.output pair\npair(a, b) :- p(a), p(b)."), Points);
	TestTrue(FString::Printf(TEXT("a join of everything with everything stops past its derived facts (%s)"), *Joined),
		Joined.Contains(TEXT("budget of 20000 derived facts")));

	FEngine Doubling;
	const FString Grown = Derive(*this, Doubling, TEXT(".decl s(x: symbol)\n.output s\ns(\"ab\").\ns(cat(x, x)) :- s(x)."));
	TestTrue(FString::Printf(TEXT("a text doubled each round stops past its new text (%s)"), *Grown),
		Grown.Contains(TEXT("budget of 100000 characters of new text")));
	int32 Longest = 0;
	for (const TArray<FValue>& Row : Doubling.Rows(TEXT("s")))
	{
		Longest = FMath::Max(Longest, Row[0].Text.Len());
	}
	TestTrue(FString::Printf(TEXT("its longest text is near the budget, not past it twice (%d)"), Longest), Longest <= 200000);

	// match: a pattern that does not compile is refused at load, naming the line; one that a backtracking matcher
	// runs on for ever answers in a pass.
	FEngine Refused;
	const FString PatternError = Refused.LoadSouffle(TEXT(".decl in(s: symbol)\n.decl hit(s: symbol)\nhit(s) :- in(s), match(\"(a)\\\\1\", s)."));
	TestTrue(FString::Printf(TEXT("a backreference is refused at load (%s)"), *PatternError),
		PatternError.Contains(TEXT("line 3")) && PatternError.Contains(TEXT("backreference")));
	FFactSet Runs;
	Runs.Add(TEXT("in"), {FValue::Symbol(FString::ChrN(5000, TEXT('a')) + TEXT("c"))});
	Runs.Add(TEXT("in"), {FValue::Symbol(TEXT("aaab"))});
	Runs.Add(TEXT("in"), {FValue::Symbol(TEXT("xaby"))});
	FEngine Nested;
	const double Began = FPlatformTime::Seconds();
	TestEqual(TEXT("(a+)+b over a long run of a's finishes"), Derive(*this, Nested,
		TEXT(".decl in(s: symbol)\n.decl hit(s: symbol)\n.decl has(s: symbol)\n.output hit, has\n")
		TEXT("hit(s) :- in(s), match(\"(a+)+b\", s).\nhas(s) :- in(s), contains(\"ab\", s)."), Runs), FString());
	TestTrue(TEXT("at once"), FPlatformTime::Seconds() - Began < 2.0);
	TestEqual(TEXT("matching only aaab"), Nested.Rows(TEXT("hit")).Num(), 1);
	TestEqual(TEXT("contains finds ab in two"), Nested.Rows(TEXT("has")).Num(), 2);

	// Apply spends a budget of its own, and a Reset after a stop starts afresh.
	FEngine Chain;
	FFactSet Start;
	Start.Add(TEXT("edge"), {FValue::Number(0), FValue::Number(1)});
	TestEqual(TEXT("a closure over one edge finishes"), Derive(*this, Chain,
		TEXT(".decl edge(a: number, b: number)\n.decl reach(a: number, b: number)\n.output reach\n")
		TEXT("reach(a, b) :- edge(a, b).\nreach(a, c) :- reach(a, b), edge(b, c)."), Start), FString());
	TArray<FFact> Edges;
	for (int32 Index = 1; Index < 600; ++Index)
	{
		Edges.Add(FFact{TEXT("edge"), {FValue::Number(Index), FValue::Number(Index + 1)}});
	}
	Chain.Apply(Edges, {});
	TestTrue(FString::Printf(TEXT("an Apply whose closure is past the budget stops (%s)"), *Chain.Stopped()), !Chain.Stopped().IsEmpty());
	FEngine::FBudget Wide;
	Chain.SetBudget(Wide);
	FFactSet Whole = Start;
	for (const FFact& Edge : Edges)
	{
		Whole.Add(Edge.Name, Edge.Args);
	}
	FString Error;
	TestTrue(TEXT("a Reset under the default budget finishes"), Chain.Reset(Whole, Error) && Chain.Stopped().IsEmpty());
	TestEqual(TEXT("with the whole closure"), Chain.Rows(TEXT("reach")).Num(), 600 * 601 / 2);

	// clingo's syntax (the asset audit's) under the same budget: Stopped() says why.
	FEngine Clingo;
	TestEqual(TEXT("a clingo program loads"), Clingo.Load(TEXT("pair(X,Y) :- p(X), p(Y).")), FString());
	Clingo.SetBudget(Tight());
	TArray<FAtomText> Facts;
	for (int32 Index = 0; Index < 400; ++Index)
	{
		Facts.Add(FAtomText{TEXT("p"), {FString::FromInt(Index)}});
	}
	Clingo.Reset(Facts);
	TestTrue(FString::Printf(TEXT("and stops past its derived facts (%s)"), *Clingo.Stopped()), Clingo.Stopped().Contains(TEXT("derived facts")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
