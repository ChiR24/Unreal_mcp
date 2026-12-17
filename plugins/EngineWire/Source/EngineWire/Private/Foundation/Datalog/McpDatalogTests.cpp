// Copyright (c) 2025 EngineWire Contributors

#include "Foundation/Datalog/McpDatalog.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Math/RandomStream.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDatalogTest, "EngineWire.Foundation.Datalog",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Named, not anonymous: in a unity build every anonymous namespace of the blob is one, and a `Program` there is hidden
// by any parameter of that name in a file compiled after it (C4459, an error here).
namespace McpDatalogTestData
{
// Recursion, negation over a recursive relation, a variable twice in one literal, `_`, and a constant: the shapes
// the project audits use (reachability from roots, cycles, what nothing reaches).
const TCHAR* const Program = TEXT(R"DL(
% reach over edges, from roots
reach(A) :- root(A).
reach(B) :- reach(A), edge(A,B).
path(A,B) :- edge(A,B), mid(A), mid(B).
path(A,C) :- path(A,B), edge(B,C), mid(C).
mid(A) :- edge(A,_), edge(_,A).
cyclic(A) :- path(A,A).
lost(A) :- node(A), not reach(A), not pinned(A).
loud(A) :- lost(A), tag(A,"loud").
#show reach/1. #show cyclic/1. #show lost/1. #show loud/1. #show path/2.
)DL");

FString Key(const McpDatalog::FAtomText& Atom)
{
	return Atom.Name + TEXT("(") + FString::Join(Atom.Args, TEXT(",")) + TEXT(")");
}

TSet<FString> Keys(const TArray<McpDatalog::FAtomText>& Atoms)
{
	TSet<FString> Out;
	for (const McpDatalog::FAtomText& Atom : Atoms)
	{
		Out.Add(Key(Atom));
	}
	return Out;
}

McpDatalog::FAtomText Fact(const TCHAR* Name, int32 A, int32 B = INDEX_NONE)
{
	McpDatalog::FAtomText Out;
	Out.Name = Name;
	Out.Args.Add(FString::FromInt(A));
	if (B != INDEX_NONE)
	{
		Out.Args.Add(FString::FromInt(B));
	}
	return Out;
}
} // namespace McpDatalogTestData

bool FMcpDatalogTest::RunTest(const FString&)
{
	using namespace McpDatalog;
	using namespace McpDatalogTestData;
	FEngine Bad;
	TestFalse(TEXT("a negation inside a recursion is refused"), Bad.Load(TEXT("p(X) :- q(X), not p(X).")).IsEmpty());
	TestFalse(TEXT("an unsafe rule is refused"), Bad.Load(TEXT("p(X) :- not q(X).")).IsEmpty());
	TestFalse(TEXT("a constraint is refused"), Bad.Load(TEXT(":- p(X).")).IsEmpty());

	FEngine Live;
	const FString Error = Live.Load(Program);
	if (!TestTrue(FString::Printf(TEXT("the program loads (%s)"), *Error), Error.IsEmpty()))
	{
		return false;
	}
	// A random graph changed by random batches; after each, the kept answer must equal one derived from scratch.
	FRandomStream Random(7);
	TMap<FString, FAtomText> Edb;
	const int32 Nodes = 40;
	for (int32 N = 0; N < Nodes; ++N)
	{
		Edb.Add(Key(Fact(TEXT("node"), N)), Fact(TEXT("node"), N));
	}
	TArray<FAtomText> Start;
	Edb.GenerateValueArray(Start);
	Live.Reset(Start);
	int32 Mismatches = 0, Overdeleted = 0, Rederived = 0;
	for (int32 Round = 0; Round < 300; ++Round)
	{
		TArray<FAtomText> Add, Remove;
		for (int32 Op = Random.RandRange(1, 6); Op > 0; --Op)
		{
			const int32 Kind = Random.RandRange(0, 9);
			FAtomText Each = Kind < 7 ? Fact(TEXT("edge"), Random.RandRange(0, Nodes - 1), Random.RandRange(0, Nodes - 1))
				: Kind == 7 ? Fact(TEXT("root"), Random.RandRange(0, Nodes - 1)) : Kind == 8 ? Fact(TEXT("pinned"), Random.RandRange(0, Nodes - 1))
				: Fact(TEXT("tag"), Random.RandRange(0, Nodes - 1));
			if (Kind == 9)
			{
				Each.Args.Add(TEXT("loud"));
			}
			const FString Name = Key(Each);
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
		const FChanges Changes = Live.Apply(Add, Remove);
		Overdeleted += Changes.Overdeleted;
		Rederived += Changes.Rederived;
		FEngine Fresh;
		Fresh.Load(Program);
		TArray<FAtomText> All;
		Edb.GenerateValueArray(All);
		Fresh.Reset(All);
		const TSet<FString> Want = Keys(Fresh.Shown()), Got = Keys(Live.Shown());
		if (Want.Num() != Got.Num() || Want.Difference(Got).Num() > 0)
		{
			if (++Mismatches == 1)
			{
				AddError(FString::Printf(TEXT("round %d: kept answer %d facts, from scratch %d; first missing %s, first extra %s"), Round,
					Got.Num(), Want.Num(), *FString::Join(Want.Difference(Got).Array(), TEXT(" ")).Left(300),
					*FString::Join(Got.Difference(Want).Array(), TEXT(" ")).Left(300)));
			}
		}
	}
	TestEqual(TEXT("after 300 random changes the kept answer always equals the answer from scratch"), Mismatches, 0);
	TestTrue(TEXT("deletions went through over-deletion and rederivation"), Overdeleted > 0 && Rederived > 0);

	// The changes an Apply reports are exactly the difference between the answers.
	FEngine Small;
	Small.Load(TEXT("reach(A) :- root(A). reach(B) :- reach(A), edge(A,B). #show reach/1."));
	Small.Reset({Fact(TEXT("root"), 1), Fact(TEXT("edge"), 1, 2), Fact(TEXT("edge"), 2, 3), Fact(TEXT("edge"), 1, 3)});
	FChanges Cut = Small.Apply({}, {Fact(TEXT("edge"), 2, 3)});
	TestEqual(TEXT("cutting one of two ways to 3 changes nothing shown"), Cut.Added.Num() + Cut.Removed.Num(), 0);
	TestEqual(TEXT("but 3 was over-deleted and rederived"), Cut.Rederived, 1);
	Cut = Small.Apply({}, {Fact(TEXT("edge"), 1, 3)});
	TestTrue(TEXT("cutting the other loses reach(3)"), Cut.Removed.Num() == 1 && Cut.Removed[0].Args[0] == TEXT("3"));

	// The program's own facts hold beside the facts given: one of a derived relation (reach(1)) is evaluated with its
	// rules, one of an input relation (edge(1,2)) is kept through every Reset, and an Apply removing it leaves it.
	FEngine Stating;
	const FString StatingError = Stating.Load(TEXT("reach(1). edge(1,2). reach(B) :- reach(A), edge(A,B). #show reach/1."));
	TestTrue(FString::Printf(TEXT("a program with facts loads (%s)"), *StatingError), StatingError.IsEmpty());
	const TSet<FString> Before = Keys(Stating.Shown());
	TestTrue(TEXT("its facts derive before any are given"), Before.Num() == 2 && Before.Contains(TEXT("reach(1)")) && Before.Contains(TEXT("reach(2)")));
	Stating.Reset({Fact(TEXT("edge"), 2, 3)});
	const TSet<FString> Given = Keys(Stating.Shown());
	TestTrue(TEXT("and with the facts given"), Given.Num() == 3 && Given.Contains(TEXT("reach(1)")) && Given.Contains(TEXT("reach(3)")));
	const FChanges Kept = Stating.Apply({}, {Fact(TEXT("edge"), 1, 2)});
	TestEqual(TEXT("removing a fact the program states changes nothing"), Kept.Added.Num() + Kept.Removed.Num(), 0);
	const FChanges Went = Stating.Apply({}, {Fact(TEXT("edge"), 2, 3)});
	TestTrue(TEXT("removing a given one does"), Went.Removed.Num() == 1 && Went.Removed[0].Args[0] == TEXT("3"));
	return true;
}
#endif
