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
	Budget.Steps = 1000000;
	Budget.Derived = 20000;
	Budget.Text = 100000;
	return Budget;
}

// Loads Program (Soufflé's syntax) under the tight budget (its own facts derived under it too) and derives from Facts:
// the error, empty when it finished.
FString Derive(FAutomationTestBase& Test, McpDatalog::FEngine& Engine, const TCHAR* Program, const McpDatalog::FFactSet& Facts = McpDatalog::FFactSet())
{
	Engine.SetBudget(Tight());
	const FString LoadError = Engine.LoadSouffle(Program);
	Test.TestTrue(FString::Printf(TEXT("the program loads (%s)"), *LoadError), LoadError.IsEmpty());
	FString Error;
	const bool bFinished = Engine.Reset(Facts, Error);
	Test.TestTrue(TEXT("Reset answers false exactly when the evaluation stopped"), bFinished == Engine.Stopped().IsEmpty());
	Test.TestEqual(TEXT("its error is why"), Error, Engine.Stopped());
	return Error;
}

bool Work(FAutomationTestBase& Test);
bool Weighed(FAutomationTestBase& Test);

// A round that evaluates an expression of 200 operators, one that writes a float as text, and one that copies a text of
// 32,768 characters: each spends what its round costs (McpDatalogBudget.cpp).
FString LongSum()
{
	FString Program = TEXT(".decl c(x: number)\n.output c\nc(0).\nc(x");
	for (int32 Index = 0; Index < 200; ++Index)
	{
		Program += TEXT(" + 1");
	}
	return Program + TEXT(") :- c(x).");
}
const TCHAR* const FloatText = TEXT(".decl c(x: float)\n.output c\nc(0.0).\nc(x + 0.1) :- c(x), to_string(x) != \"\".");
const TCHAR* const LongCopy = TEXT(".decl s(x: symbol)\n.decl c(i: number, y: symbol)\n.output c\ns(\"ab\").\n")
	TEXT("s(cat(x, x)) :- s(x), strlen(x) < 20000.\nc(0, y) :- s(y), strlen(y) >= 20000.\nc(i + 1, cat(y, \"\")) :- c(i, y).");
} // namespace McpDatalogBudgetTest

bool FMcpDatalogBudgetTest::RunTest(const FString&)
{
	using namespace McpDatalog;
	using namespace McpDatalogBudgetTest;

	FEngine Counter;
	const double CountBegan = FPlatformTime::Seconds();
	const FString Runaway = Derive(*this, Counter, TEXT(".decl c(x: number)\n.output c\nc(0).\nc(x + 1) :- c(x)."));
	TestTrue(FString::Printf(TEXT("a rule that counts up without end stops past its steps (%s)"), *Runaway),
		Runaway.Contains(TEXT("budget of 1000000 steps")));
	TestTrue(TEXT("having derived only what it reached"), Counter.Rows(TEXT("c")).Num() < 20000);
	TestTrue(TEXT("at once, its load's derivation and the Reset both"), FPlatformTime::Seconds() - CountBegan < 2.0);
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
	return Work(*this);
}

// Every kind of work an evaluation does is spent (McpDatalogBudget.cpp), so a budget of steps bounds its time whatever
// the rules' shape, and a program is derived only under the budget its caller set.
bool McpDatalogBudgetTest::Work(FAutomationTestBase& Test)
{
	using namespace McpDatalog;
	const TCHAR* const Counting = TEXT(".decl c(x: number)\n.output c\nc(0).\nc(x + 1) :- c(x).");
	FEngine Deferred;
	Test.TestEqual(TEXT("a program loads without deriving"), Deferred.LoadSouffle(Counting, false), FString());
	Test.TestTrue(TEXT("and holds nothing, stopped by nothing, until its Reset"), Deferred.Rows(TEXT("c")).Num() == 0 && Deferred.Stopped().IsEmpty());
	FEngine AtLoad;
	AtLoad.SetBudget(Tight());
	Test.TestEqual(TEXT("a program whose own facts run away still loads"), AtLoad.LoadSouffle(Counting), FString());
	Test.TestTrue(FString::Printf(TEXT("its own facts derive under the budget set before the load (%s)"), *AtLoad.Stopped()),
		AtLoad.Stopped().Contains(TEXT("budget of 1000000 steps")));

	// An index a join builds and an order a range scan sorts spend each row put in them, and a scan spends each row it
	// walks, one its comparison skips too: over 200,000 rows, each is past the tight budget at its first probes.
	FFactSet Big;
	for (int32 Index = 0; Index < 200000; ++Index)
	{
		Big.Add(TEXT("big"), {FValue::Number(Index), FValue::Number(Index % 7)});
	}
	for (int32 Index = 0; Index < 3; ++Index)
	{
		Big.Add(TEXT("probe"), {FValue::Number(Index)});
	}
	const FString Decls = TEXT(".decl big(x: number, y: number)\n.decl probe(x: number)\n.decl hit(x: number)\n.output hit\n");
	FEngine Indexed, Ranged;
	const FString IndexStop = Derive(Test, Indexed, *(Decls + TEXT("hit(x) :- probe(x), big(x, _).")), Big);
	Test.TestTrue(FString::Printf(TEXT("a join that indexes 200,000 rows spends each row it puts in the index (%s)"), *IndexStop), IndexStop.Contains(TEXT("steps")));
	const FString RangeStop = Derive(Test, Ranged, *(Decls + TEXT("hit(x) :- probe(x), big(z, _), z > x + 1000000000.")), Big);
	Test.TestTrue(FString::Printf(TEXT("a scan whose comparison skips every row spends each row it walks and sorts (%s)"), *RangeStop), RangeStop.Contains(TEXT("steps")));

	// One fact a round, a join of everything, a long expression, a float written as text and a long text copied each
	// round, under one budget of steps: each stops past it, in about the same time.
	FEngine::FBudget Same;
	Same.Steps = 4000000;
	FFactSet Points;
	for (int32 Index = 0; Index < 2000; ++Index)
	{
		Points.Add(TEXT("p"), {FValue::Number(Index)});
	}
	const FString Shapes[] = {Counting, TEXT(".decl p(x: number)\n.decl pair(a: number, b: number)\npair(a, b) :- p(a), p(b)."), LongSum(), FloatText, LongCopy};
	const TCHAR* const Names[] = {TEXT("one fact a round"), TEXT("a join of everything"), TEXT("a sum of 200"), TEXT("a float as text"), TEXT("a long text copied")};
	FString Took;
	for (int32 Shape = 0; Shape < int32(UE_ARRAY_COUNT(Shapes)); ++Shape)
	{
		FString Error;
		double Seconds = 0.0;
		for (int32 Try = 0; Try < 3 && (Try == 0 || Seconds >= 1.0); ++Try) // best of three: the machine may be busy
		{
			FEngine Engine;
			Engine.SetBudget(Same);
			Error.Reset();
			const double Began = FPlatformTime::Seconds();
			Engine.LoadSouffle(Shapes[Shape], false);
			Test.TestFalse(FString::Printf(TEXT("%s stops"), Names[Shape]), Engine.Reset(Shape == 1 ? Points : FFactSet(), Error));
			Seconds = FPlatformTime::Seconds() - Began;
		}
		Took += FString::Printf(TEXT(", %s %.0f ms"), Names[Shape], Seconds * 1000.0);
		Test.TestTrue(FString::Printf(TEXT("%s: past its steps (%s)"), Names[Shape], *Error), Error.Contains(TEXT("budget of 4000000 steps")));
		Test.TestTrue(FString::Printf(TEXT("%s: within a second (%.2f s)"), Names[Shape], Seconds), Seconds < 1.0);
	}
	Test.AddInfo(TEXT("4,000,000 steps") + Took);
	return Weighed(Test);
}

// Each operator, conversion and pass over a text is spent by its cost, so under one budget a round that evaluates a
// long expression, writes a float as text or copies a long text reaches that many fewer rounds (spent as one step a
// call and a step for 64 characters, the sum and the float reached 14,000 rounds and the copy 600); and match keeps its
// patterns case for case.
bool McpDatalogBudgetTest::Weighed(FAutomationTestBase& Test)
{
	using namespace McpDatalog;
	struct FShape
	{
		FString Program;
		int32 Most = 0; // the most rounds 1,000,000 steps reach
	};
	const FShape Rounds[] = {{LongSum(), 5000}, {FloatText, 3000}, {LongCopy, 200}};
	for (const FShape& Shape : Rounds)
	{
		FEngine Engine;
		const FString Stop = Derive(Test, Engine, *Shape.Program);
		const int32 Reached = Engine.Rows(TEXT("c")).Num();
		Test.TestTrue(FString::Printf(TEXT("each round spends what it costs: under %d rounds (%d, %s)"), Shape.Most, Reached, *Stop),
			Stop.Contains(TEXT("budget of 1000000 steps")) && Reached > 10 && Reached < Shape.Most);
	}
	FEngine Cased;
	FFactSet Words;
	Words.Add(TEXT("in"), {FValue::Symbol(TEXT("ABC"))});
	Words.Add(TEXT("in"), {FValue::Symbol(TEXT("abc"))});
	Test.TestEqual(TEXT("two patterns that differ only in case both run"), Derive(Test, Cased,
		TEXT(".decl in(s: symbol)\n.decl up(s: symbol)\n.decl low(s: symbol)\n.output up, low\n")
		TEXT("up(s) :- in(s), match(\"[A-Z]+\", s).\nlow(s) :- in(s), match(\"[a-z]+\", s)."), Words), FString());
	const TArray<TArray<FValue>> Up = Cased.Rows(TEXT("up"));
	const TArray<TArray<FValue>> Low = Cased.Rows(TEXT("low"));
	Test.TestTrue(TEXT("[A-Z]+ matches only ABC"), Up.Num() == 1 && Up[0][0].Text.Equals(TEXT("ABC"), ESearchCase::CaseSensitive));
	Test.TestTrue(TEXT("and [a-z]+ only abc, each compiled for itself"), Low.Num() == 1 && Low[0][0].Text.Equals(TEXT("abc"), ESearchCase::CaseSensitive));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
