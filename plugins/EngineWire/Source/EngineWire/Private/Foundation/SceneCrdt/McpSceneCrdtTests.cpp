// Copyright (c) 2025 EngineWire Contributors

#include "Foundation/SceneCrdt/McpSceneCrdt.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Math/RandomStream.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpSceneCrdtTest, "EngineWire.Foundation.SceneCrdt",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
// No node is its own ancestor: the walk up from each ends at the root within as many steps as there are nodes.
bool Acyclic(const McpSceneCrdt::FReplica& Replica)
{
	const TArray<FString> All = Replica.Known();
	for (const FString& Node : All)
	{
		FString Up = Replica.ParentOf(Node);
		for (int32 Steps = 0; !Up.IsEmpty(); ++Steps)
		{
			if (Steps > All.Num() || Up == Node)
			{
				return false;
			}
			Up = Replica.ParentOf(Up);
		}
	}
	return true;
}
} // namespace

bool FMcpSceneCrdtTest::RunTest(const FString&)
{
	using namespace McpSceneCrdt;
	// Two copies move two nodes under each other at once: one move wins everywhere, and there is no cycle.
	{
		FReplica A(TEXT("a")), B(TEXT("b"));
		B.Merge(A);
		A.Add(TEXT("x"));
		A.Add(TEXT("y"));
		B.Merge(A);
		A.Move(TEXT("x"), TEXT("y"));
		B.Move(TEXT("y"), TEXT("x"));
		A.Merge(B);
		B.Merge(A);
		TestEqual(TEXT("crossed moves converge"), A.Digest(), B.Digest());
		TestTrue(TEXT("crossed moves leave no cycle"), Acyclic(A));
		TestTrue(TEXT("one of the crossed moves holds"), (A.ParentOf(TEXT("x")) == TEXT("y")) != (A.ParentOf(TEXT("y")) == TEXT("x")));
	}
	// A remove takes away only the adds it saw: an add it had not seen survives it.
	{
		FReplica A(TEXT("a")), B(TEXT("b"));
		A.Add(TEXT("n"));
		B.Merge(A);
		B.Remove(TEXT("n"));
		A.Add(TEXT("n"));
		A.Merge(B);
		B.Merge(A);
		TestTrue(TEXT("an unseen add wins over a remove"), A.Alive(TEXT("n")) && B.Alive(TEXT("n")));
		B.Remove(TEXT("n"));
		A.Merge(B);
		TestFalse(TEXT("a remove that saw every add removes"), A.Alive(TEXT("n")));
	}
	// Last writer wins per property, whatever order the writes arrive in.
	{
		FReplica A(TEXT("a")), B(TEXT("b")), C(TEXT("c"));
		const FOp First = A.Set(TEXT("n"), TEXT("Location"), TEXT("1"));
		B.Merge(A);
		const FOp Second = B.Set(TEXT("n"), TEXT("Location"), TEXT("2"));
		C.Apply(Second);
		C.Apply(First);
		TestEqual(TEXT("the later write wins out of order"), C.ValueOf(TEXT("n"), TEXT("Location")) ? *C.ValueOf(TEXT("n"), TEXT("Location")) : FString(), FString(TEXT("2")));
	}

	// Random operations on four copies, exchanged in random order, in random part, and again: every copy ends the same,
	// equal to one that applied every operation in stamp order, and none holds a cycle at any point.
	FRandomStream Random(11);
	int32 Diverged = 0, Cycles = 0, Skipped = 0;
	for (int32 Trial = 0; Trial < 40; ++Trial)
	{
		TArray<FReplica> Copies;
		for (int32 At = 0; At < 4; ++At)
		{
			Copies.Emplace(FString::Printf(TEXT("r%d"), At));
		}
		const auto NodeName = [&Random]() { return FString::Printf(TEXT("n%d"), Random.RandRange(0, 9)); };
		for (int32 Step = 0; Step < 200; ++Step)
		{
			FReplica& Here = Copies[Random.RandRange(0, 3)];
			const int32 Kind = Random.RandRange(0, 9);
			if (Kind < 2) Here.Add(NodeName());
			else if (Kind < 3) Here.Remove(NodeName());
			else if (Kind < 7) Here.Move(NodeName(), Random.RandRange(0, 3) == 0 ? FString() : NodeName());
			else Here.Set(NodeName(), Random.RandRange(0, 1) ? TEXT("Location") : TEXT("Mesh"), FString::FromInt(Random.RandRange(0, 99)));
			if (Random.RandRange(0, 3) == 0)
			{
				// A random part of one copy's log, shuffled, to another.
				const FReplica& From = Copies[Random.RandRange(0, 3)];
				FReplica& To = Copies[Random.RandRange(0, 3)];
				TArray<FOp> Part = From.Log().FilterByPredicate([&Random](const FOp&) { return Random.FRand() < 0.5f; });
				for (int32 At = Part.Num() - 1; At > 0; --At)
				{
					Part.Swap(At, Random.RandRange(0, At));
				}
				for (const FOp& Op : Part)
				{
					To.Apply(Op);
				}
				Cycles += Acyclic(To) ? 0 : 1;
			}
		}
		for (int32 Round = 0; Round < 2; ++Round)
		{
			for (FReplica& To : Copies)
			{
				for (const FReplica& From : Copies)
				{
					To.Merge(From);
				}
			}
		}
		TArray<FOp> All = Copies[0].Log();
		All.Sort([](const FOp& L, const FOp& R) { return L.Stamp < R.Stamp; });
		FReplica InOrder(TEXT("order"));
		for (const FOp& Op : All)
		{
			// Each operation through JSON, as it would come off disk.
			FOp Read;
			InOrder.Apply(FromJson(ToJson(Op), Read) ? Read : FOp());
		}
		for (const FReplica& Copy : Copies)
		{
			Diverged += Copy.Digest() == InOrder.Digest() ? 0 : 1;
			Cycles += Acyclic(Copy) ? 0 : 1;
		}
		for (const FOp& Op : All)
		{
			Skipped += Op.Kind == EOp::Move && Op.Node != Op.Parent && InOrder.ParentOf(Op.Node) != Op.Parent ? 1 : 0;
		}
	}
	TestEqual(TEXT("every copy converges to the stamp-order state"), Diverged, 0);
	TestEqual(TEXT("no copy ever holds a cycle"), Cycles, 0);
	TestTrue(TEXT("the random moves did make would-be cycles and later moves"), Skipped > 0);
	return true;
}
#endif
