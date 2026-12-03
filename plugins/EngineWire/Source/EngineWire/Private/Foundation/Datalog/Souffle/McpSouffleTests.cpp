// Copyright (c) 2025 EngineWire Contributors

#include "Foundation/Datalog/McpDatalog.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Math/RandomStream.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpSouffleTest, "EngineWire.Foundation.DatalogSouffle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpSouffleTest
{
// Recursion, negation of a lower stratum, aggregates grouped by a variable and over the whole relation, an aggregate's
// result used again above it, a head built by functors, and a float mean.
const TCHAR* const Graph = TEXT(R"DL(
.decl node(a: number)
.decl edge(a: number, b: number, w: number)
.decl root(a: number)
.decl tag(a: number, t: symbol)
.decl reach(r: number, a: number)
.decl reached(r: number, n: number)
.decl cheapest(a: number, w: number)
.decl heavy(a: number, s: number)
.decl lonely(a: number)
.decl label(a: number, l: symbol)
.decl avgw(a: number, m: float)
.decl far(a: number)
.decl total(n: number)
.output reached, cheapest, heavy, lonely, label, avgw, far, total
reach(r, r) :- root(r).
reach(r, b) :- reach(r, a), edge(a, b, _).
reached(r, n) :- root(r), n = count : { reach(r, _) }.
cheapest(a, w) :- edge(a, _, _), w = min x : { edge(a, _, x) }.
heavy(a, s) :- node(a), s = sum x : { edge(a, _, x) }, s > 10.
lonely(a) :- node(a), !reach(_, a).
label(a, cat(t, "-", to_string(n))) :- tag(a, t), reached(a, n).
avgw(a, m) :- edge(a, _, _), m = mean x : { edge(a, _, x) }.
far(a) :- reached(a, n), n >= 5, !lonely(a).
total(n) :- n = count : { edge(_, _, _) }.
)DL");

FString AtomKey(const McpDatalog::FAtomText& Atom)
{
	return Atom.Name + TEXT("(") + FString::Join(Atom.Args, TEXT(",")) + TEXT(")");
}

TSet<FString> AtomKeys(const TArray<McpDatalog::FAtomText>& Atoms)
{
	TSet<FString> Out;
	for (const McpDatalog::FAtomText& Atom : Atoms)
	{
		Out.Add(AtomKey(Atom));
	}
	return Out;
}

McpDatalog::FFact Fact(const TCHAR* Name, TArray<McpDatalog::FValue> Args)
{
	return McpDatalog::FFact{Name, MoveTemp(Args)};
}

FString Show(const McpDatalog::FFact& F)
{
	TArray<FString> Args;
	for (const McpDatalog::FValue& V : F.Args)
	{
		Args.Add(V.ToString());
	}
	return F.Name + TEXT("(") + FString::Join(Args, TEXT(",")) + TEXT(")");
}

TSet<FString> RowsOf(const McpDatalog::FEngine& Engine, const TCHAR* Name)
{
	TSet<FString> Out;
	for (const TArray<McpDatalog::FValue>& Row : Engine.Rows(Name))
	{
		TArray<FString> Args;
		for (const McpDatalog::FValue& V : Row)
		{
			Args.Add(V.ToString());
		}
		Out.Add(FString::Join(Args, TEXT(",")));
	}
	return Out;
}
} // namespace McpSouffleTest

bool FMcpSouffleTest::RunTest(const FString&)
{
	using namespace McpDatalog;
	using namespace McpSouffleTest;
	const auto Refused = [this](const TCHAR* What, const TCHAR* Source)
	{
		FEngine Bad;
		const FString Error = Bad.LoadSouffle(Source);
		TestFalse(FString::Printf(TEXT("%s is refused"), What), Error.IsEmpty());
	};
	Refused(TEXT("an undeclared relation"), TEXT(".decl p(a: number)\np(x) :- q(x)."));
	Refused(TEXT("a wrong arity"), TEXT(".decl p(a: number)\n.decl q(a: number, b: number)\np(x) :- q(x)."));
	Refused(TEXT("a symbol in a number column"), TEXT(".decl p(a: number)\n.decl q(a: symbol)\np(x) :- q(x)."));
	Refused(TEXT("a sum of symbols"), TEXT(".decl p(n: number)\n.decl q(a: symbol)\np(n) :- n = sum x : { q(x) }."));
	Refused(TEXT("an aggregate inside its own recursion"), TEXT(".decl p(n: number)\np(n) :- p(m), n = count : { p(_) }, n > m."));
	Refused(TEXT("a negation inside its own recursion"), TEXT(".decl p(n: number)\n.decl q(n: number)\np(x) :- q(x), !p(x)."));
	Refused(TEXT("an unbound head variable"), TEXT(".decl p(n: number)\n.decl q(n: number)\np(y) :- q(x)."));
	Refused(TEXT("a functor never given"), TEXT(".functor half(x: number): number\n.decl p(n: number)\n.decl q(n: number)\np(@half(x)) :- q(x)."));
	Refused(TEXT("a record type"), TEXT(".type Pair = [a: number, b: number]\n.decl p(x: Pair)"));

	// Built-ins, precedence, number-to-float widening, division by zero, strings, regular expressions, a native functor.
	FEngine Calc;
	Calc.SetFunctor(TEXT("half"), [](TArrayView<const FValue> Args, FValue& Out)
	{
		if (Args[0].Int % 2 != 0)
		{
			return false; // no value: the rule does not fire
		}
		Out = FValue::Number(Args[0].Int / 2);
		return true;
	});
	const FString CalcError = Calc.LoadSouffle(TEXT(R"DL(
.functor half(x: number): number
.decl in(x: number, s: symbol)
.decl out(k: symbol, v: symbol)
.output out
out("prec", to_string(2 + 3 * 4 ^ 2 - 10 / 3)) :- in(1, _).
out("float", to_string(x / 4.0)) :- in(x, _), x = 6.
out("div0", to_string(x / 0)) :- in(x, _).
out("cat", cat(lower(s), upper(s), to_string(strlen(s)))) :- in(_, s), s = "AbC".
out("sub", substr(s, 1, 2)) :- in(_, s), s = "AbC".
out("half", to_string(@half(x))) :- in(x, _).
out("match", s) :- in(_, s), match("[A-Z][a-z]+", s).
out("has", s) :- in(_, s), contains("b", s).
out("lacks", s) :- in(_, s), !contains("b", s).
out("nomatch", s) :- in(_, s), !match("[A-Z][a-z]+", s).
out("num", to_string(to_number("41") + 1)) :- in(1, _).
out("min", to_string(min(x, 3, 9))) :- in(x, _), x = 6.
out("neg", to_string(-x)) :- in(x, _), x = 6.
out("bits", to_string(x band 3 bor 8)) :- in(x, _), x = 6.
)DL"));
	if (!TestTrue(FString::Printf(TEXT("the calculator loads (%s)"), *CalcError), CalcError.IsEmpty()))
	{
		return false;
	}
	FFactSet In;
	In.Add(TEXT("in"), {FValue::Number(1), FValue::Symbol(TEXT("AbC"))});
	In.Add(TEXT("in"), {FValue::Number(6), FValue::Symbol(TEXT("Zed"))});
	FString ResetError;
	TestTrue(TEXT("typed facts load"), Calc.Reset(In, ResetError));
	const TSet<FString> Got = RowsOf(Calc, TEXT("out"));
	const TArray<FString> Want = {TEXT("prec,47"), TEXT("float,1.5"), TEXT("cat,abcABC3"), TEXT("sub,bC"), TEXT("half,3"), TEXT("match,Zed"),
		TEXT("has,AbC"), TEXT("lacks,Zed"), TEXT("nomatch,AbC"), TEXT("num,42"), TEXT("min,3"), TEXT("neg,-6"), TEXT("bits,10")};
	for (const FString& Each : Want)
	{
		TestTrue(FString::Printf(TEXT("out(%s) holds (got %s)"), *Each, *FString::Join(Got.Array(), TEXT(" "))), Got.Contains(Each));
	}
	TestEqual(TEXT("nothing else holds: no value for x / 0 or @half(1), AbC does not match"), Got.Num(), Want.Num());
	FFactSet Wrong;
	Wrong.Add(TEXT("in"), {FValue::Symbol(TEXT("one")), FValue::Symbol(TEXT("AbC"))});
	TestFalse(TEXT("a fact of the wrong column type is refused"), Calc.Reset(Wrong, ResetError));
	TestTrue(TEXT("and the refusal names the column"), ResetError.Contains(TEXT("column 1")));

	// A random graph changed by random batches: after each, the kept answer equals one derived from scratch, and the
	// change reported is exactly the difference between the answers before and after.
	FEngine Live;
	const FString Error = Live.LoadSouffle(Graph);
	if (!TestTrue(FString::Printf(TEXT("the graph program loads (%s)"), *Error), Error.IsEmpty()))
	{
		return false;
	}
	FRandomStream Random(11);
	const int32 Nodes = 16;
	TMap<FString, FFact> Edb;
	for (int32 N = 0; N < Nodes; ++N)
	{
		const FFact Each = Fact(TEXT("node"), {FValue::Number(N)});
		Edb.Add(Show(Each), Each);
	}
	FFactSet Start;
	for (const TPair<FString, FFact>& Each : Edb)
	{
		Start.Add(Each.Value.Name, Each.Value.Args);
	}
	Live.Reset(Start, ResetError);
	int32 Mismatches = 0, WrongChanges = 0, Overdeleted = 0, Rederived = 0;
	for (int32 Round = 0; Round < 300; ++Round)
	{
		TArray<FFact> Add, Remove;
		TSet<FString> Touched;
		for (int32 Op = Random.RandRange(1, 5); Op > 0; --Op)
		{
			const int32 Kind = Random.RandRange(0, 9);
			const int32 A = Random.RandRange(0, Nodes - 1);
			const FFact Each = Kind < 7 ? Fact(TEXT("edge"), {FValue::Number(A), FValue::Number(Random.RandRange(0, Nodes - 1)), FValue::Number(Random.RandRange(1, 9))})
				: Kind < 9 ? Fact(TEXT("root"), {FValue::Number(A)})
				: Fact(TEXT("tag"), {FValue::Number(A), FValue::Symbol(Random.RandRange(0, 1) ? TEXT("north") : TEXT("south"))});
			const FString Name = Show(Each);
			bool bTouched = false;
			Touched.Add(Name, &bTouched);
			if (bTouched)
			{
				continue; // an Apply removes before it adds: one fact changes once per batch
			}
			if (Edb.Contains(Name) && Random.FRand() < 0.6f)
			{
				Edb.Remove(Name);
				Remove.Add(Each);
			}
			else if (!Edb.Contains(Name))
			{
				Edb.Add(Name, Each);
				Add.Add(Each);
			}
		}
		const TSet<FString> Before = AtomKeys(Live.Shown());
		const FChanges Changes = Live.Apply(Add, Remove);
		Overdeleted += Changes.Overdeleted;
		Rederived += Changes.Rederived;
		const TSet<FString> After = AtomKeys(Live.Shown());
		const TSet<FString> Came = AtomKeys(Changes.Added), Went = AtomKeys(Changes.Removed);
		if (!(Came.Difference(After.Difference(Before)).Num() == 0 && After.Difference(Before).Difference(Came).Num() == 0
			&& Went.Difference(Before.Difference(After)).Num() == 0 && Before.Difference(After).Difference(Went).Num() == 0))
		{
			++WrongChanges;
		}
		FEngine Fresh;
		Fresh.LoadSouffle(Graph);
		FFactSet All;
		for (const TPair<FString, FFact>& Each : Edb)
		{
			All.Add(Each.Value.Name, Each.Value.Args);
		}
		Fresh.Reset(All, ResetError);
		const TSet<FString> Want2 = AtomKeys(Fresh.Shown());
		if (Want2.Num() != After.Num() || Want2.Difference(After).Num() > 0)
		{
			if (++Mismatches == 1)
			{
				AddError(FString::Printf(TEXT("round %d: kept %d facts, from scratch %d; missing %s; extra %s"), Round, After.Num(), Want2.Num(),
					*FString::Join(Want2.Difference(After).Array(), TEXT(" ")).Left(300), *FString::Join(After.Difference(Want2).Array(), TEXT(" ")).Left(300)));
			}
		}
	}
	TestEqual(TEXT("after 300 random changes the kept answer always equals the answer from scratch"), Mismatches, 0);
	TestEqual(TEXT("each change reported is the difference of the answers"), WrongChanges, 0);
	TestTrue(TEXT("deletions went through over-deletion and rederivation"), Overdeleted > 0 && Rederived > 0);

	// One edge's weight moves only its own node's groups.
	FEngine Small;
	Small.LoadSouffle(Graph);
	FFactSet Few;
	Few.Add(TEXT("edge"), {FValue::Number(1), FValue::Number(2), FValue::Number(5)});
	Few.Add(TEXT("edge"), {FValue::Number(1), FValue::Number(3), FValue::Number(7)});
	Few.Add(TEXT("edge"), {FValue::Number(4), FValue::Number(3), FValue::Number(2)});
	Small.Reset(Few, ResetError);
	TestTrue(TEXT("the mean of 5 and 7 is the float 6"), RowsOf(Small, TEXT("avgw")).Contains(TEXT("1,6")));
	TestTrue(TEXT("a count over nothing bound counts every edge"), RowsOf(Small, TEXT("total")).Contains(TEXT("3")));
	const FChanges Moved = Small.Apply({Fact(TEXT("edge"), {FValue::Number(1), FValue::Number(4), FValue::Number(1)})}, {});
	TestTrue(TEXT("the new cheapest edge of node 1 replaces the old"), RowsOf(Small, TEXT("cheapest")).Contains(TEXT("1,1")) && !RowsOf(Small, TEXT("cheapest")).Contains(TEXT("1,5")));
	TestTrue(TEXT("node 4's groups are untouched"), !AtomKeys(Moved.Added).Contains(TEXT("cheapest(4,2)")) && !AtomKeys(Moved.Removed).Contains(TEXT("cheapest(4,2)")));
	TestTrue(TEXT("the total follows"), RowsOf(Small, TEXT("total")).Contains(TEXT("4")) && AtomKeys(Moved.Removed).Contains(TEXT("total(3)")));
	return true;
}
#endif
