// Copyright (c) 2025 EngineWire Contributors

#include "Foundation/Solvers/ModelCheck/McpModelCheck.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpModelCheckTest, "EngineWire.Foundation.Solvers.ModelCheck",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
// A machine of locations joined by labelled edges (label = edge index); terminal locations may stop.
McpModelCheck::FModel Machine(int32 Locations, const TArray<TPair<int32, int32>>& Edges, const TArray<int32>& Terminal)
{
    McpModelCheck::FModel Model;
    Model.NumLocations = Locations;
    Model.Successors = [Edges](const McpModelCheck::FState& State, TArray<McpModelCheck::FMove>& Out)
    {
        for (int32 Edge = 0; Edge < Edges.Num(); ++Edge)
        {
            if (Edges[Edge].Key == State.Loc)
            {
                McpModelCheck::FMove& Move = Out.AddDefaulted_GetRef();
                Move.Label = Edge;
                Move.To.Loc = Edges[Edge].Value;
            }
        }
    };
    Model.IsTerminal = [Terminal](const McpModelCheck::FState& State) { return Terminal.Contains(State.Loc); };
    return Model;
}
} // namespace

// Known answers. A chain 0 -> 1 -> 2 that ends at 2: no deadlock, no livelock, every location visited. Drop the end
// flag and 2 is a deadlock reached by edges 0 then 1. A loop 1 <-> 2 beside the way to the end (0 -> 1 -> 3) is no
// livelock while 3 is reachable from it; a loop 1 <-> 2 entered by 0 -> 1 with no way out is a livelock, and location
// 3 that nothing enters is unvisited. Goals over sticky bits: two exclusive choices (A sets bit 0, B sets bit 1, each
// only when neither is set) make "bit 0 set" reachable (by A) yet soft-locked by B, the shortest such play being B.
// A search cut at MaxStates gives no soft-lock or livelock verdict.
bool FMcpModelCheckTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpModelCheck;
    const FResult Chain = Check(Machine(3, {{0, 1}, {1, 2}}, {2}));
    TestTrue(TEXT("chain: searched to the end, 3 states, 2 edges"), Chain.bExhausted && Chain.States == 3 && Chain.Edges == 2);
    TestTrue(TEXT("chain: no deadlock, no livelock, all visited"), Chain.Deadlocks == 0 && !Chain.bLivelock && Chain.Unvisited.Num() == 0);

    const FResult Stuck = Check(Machine(3, {{0, 1}, {1, 2}}, {}));
    TestTrue(TEXT("no end flag: one deadlock"), Stuck.Deadlocks == 1);
    TestTrue(TEXT("reached by edges 0 then 1"), Stuck.Deadlock.Labels == TArray<int32>({0, 1}) && Stuck.Deadlock.States.Last().Loc == 2);

    const FResult Side = Check(Machine(4, {{0, 1}, {1, 2}, {2, 1}, {1, 3}}, {3}));
    TestTrue(TEXT("a loop with a way out is no livelock"), !Side.bLivelock && Side.Deadlocks == 0);

    const FResult Loop = Check(Machine(4, {{0, 1}, {1, 2}, {2, 1}}, {3}));
    TestTrue(TEXT("a loop with no way out is a livelock"), Loop.bLivelock && Loop.Deadlocks == 0);
    TestTrue(TEXT("first entered at location 1 by edge 0"), Loop.Livelock.Labels == TArray<int32>({0}) && Loop.Livelock.States.Last().Loc == 1);
    TestTrue(TEXT("location 3 is never visited"), Loop.Unvisited == TArray<int32>({3}));
    // A way into the loop that is no loop itself: the livelock starts where the loop does, after the way in.
    const FResult Late = Check(Machine(4, {{0, 1}, {1, 2}, {2, 3}, {3, 2}}, {}));
    TestTrue(TEXT("a loop reached by a path is a livelock"), Late.bLivelock && Late.Deadlocks == 0);
    TestTrue(TEXT("first entered at location 2 by edges 0 then 1"), Late.Livelock.Labels == TArray<int32>({0, 1}) && Late.Livelock.States.Last().Loc == 2);

    FModel Choice;
    Choice.Successors = [](const FState& State, TArray<FMove>& Out)
    {
        if (!State.Has(0) && !State.Has(1))
        {
            FMove A;
            A.Label = 0;
            A.To = State;
            A.To.Set(0);
            Out.Add(A);
            FMove B;
            B.Label = 1;
            B.To = State;
            B.To.Set(1);
            Out.Add(B);
        }
    };
    Choice.IsTerminal = [](const FState& State) { return State.Has(0) || State.Has(1); };
    Choice.Goals.Add([](const FState& State) { return State.Has(0); });
    const FResult Exclusive = Check(Choice);
    TestTrue(TEXT("the goal is reachable, by A"), Exclusive.Goals[0].bReachable && Exclusive.Goals[0].Witness.Labels == TArray<int32>({0}));
    TestTrue(TEXT("and soft-locked by B"), Exclusive.Goals[0].bSoftLock && Exclusive.Goals[0].SoftLock.Labels == TArray<int32>({1}));
    TestTrue(TEXT("both ends are terminal: no deadlock"), Exclusive.Deadlocks == 0 && !Exclusive.bLivelock);

    FModel Counter;
    Counter.Successors = [](const FState& State, TArray<FMove>& Out)
    {
        FMove Next;
        Next.Label = 0;
        Next.To.Loc = State.Loc + 1;
        Out.Add(Next);
    };
    Counter.IsTerminal = [](const FState&) { return false; };
    Counter.Goals.Add([](const FState& State) { return State.Loc == 5; });
    Counter.MaxStates = 100;
    const FResult Cut = Check(Counter);
    TestTrue(TEXT("an endless counter is cut short"), !Cut.bExhausted);
    TestTrue(TEXT("its goal is reached by 5 moves"), Cut.Goals[0].bReachable && Cut.Goals[0].Witness.Labels.Num() == 5);
    TestTrue(TEXT("and no soft-lock, livelock or deadlock is claimed"), !Cut.Goals[0].bSoftLock && !Cut.bLivelock && Cut.Deadlocks == 0);
    return true;
}
#endif
