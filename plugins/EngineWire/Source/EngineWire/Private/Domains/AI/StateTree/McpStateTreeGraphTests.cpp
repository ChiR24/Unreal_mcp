// Copyright (c) 2025 EngineWire Contributors

#include "Domains/AI/StateTree/McpStateTreeGraph.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpStateTreeGraphTest, "EngineWire.AI.StateTreeGraph",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
// Node 0 is Root; each name after it becomes a child of Root, with tasks when bTasks.
McpStateTreeGraph::FProblem Tree(const TArray<const TCHAR*>& Names, bool bTasks)
{
    using namespace McpStateTreeGraph;
    FProblem Problem;
    Problem.Nodes.AddDefaulted_GetRef().Name = TEXT("Root");
    for (const TCHAR* Name : Names)
    {
        FNode& Node = Problem.Nodes.AddDefaulted_GetRef();
        Node.Name = Name;
        Node.Parent = 0;
        Node.bTasks = bTasks;
        Problem.Nodes[0].Children.Add(Problem.Nodes.Num() - 1);
    }
    return Problem;
}

McpStateTreeGraph::FTransition To(uint8 Trigger, McpStateTreeGraph::ETarget Target, int32 State = INDEX_NONE)
{
    McpStateTreeGraph::FTransition Rule;
    Rule.Trigger = Trigger;
    Rule.Target = Target;
    Rule.State = State;
    return Rule;
}

bool HasDead(const McpStateTreeGraph::FResult& Result, int32 Node, int32 Index)
{
    return Result.Dead.ContainsByPredicate([Node, Index](const McpStateTreeGraph::FTransitionRef& Ref) { return Ref.Node == Node && Ref.Index == Index; });
}
} // namespace

// Known answers. Patrol (1) and Chase (2) run tasks: Patrol succeeds into Chase or fails into a Failed stop, Chase
// completes back into Patrol: everything is used, the tree can finish, nothing is stuck. Make the states taskless and
// drop Patrol's way to Chase: Patrol, always selectable, hides Chase (unreached), and with no task to fail its
// on-failed transition is dead. A
// tick-always pair B <-> C entered from A is a sink, reached by A succeeding, and C's completion transition is dead
// because its tick transition always fires first. A conditional only child makes the root's selection fail. A linked
// state runs a subtree whose Succeeded transition completes the linked state, whose own Succeeded stops the tree.
bool FMcpStateTreeGraphTest::RunTest(const FString& Parameters)
{
    using namespace McpStateTreeGraph;
    (void)Parameters;
    FProblem Guard = Tree({TEXT("Patrol"), TEXT("Chase")}, true);
    Guard.Nodes[1].Transitions = {To(TriggerSucceeded, ETarget::State, 2), To(TriggerFailed, ETarget::Failed)};
    Guard.Nodes[2].Transitions = {To(TriggerSucceeded | TriggerFailed, ETarget::State, 1)};
    const FResult Sound = Check(Guard);
    TestTrue(TEXT("guard: searched to the end, nothing unreached or dead"), Sound.Error.IsEmpty() && Sound.bExhausted && Sound.Unreached.Num() == 0 && Sound.Dead.Num() == 0);
    TestTrue(TEXT("guard: finishes when Patrol fails, never stuck"), Sound.bFinishes && Sound.FinishPlay.Num() == 2 && !Sound.bSink && !Sound.bSelectionStop);

    FProblem Idle = Guard;
    Idle.Nodes[1].bTasks = false;
    Idle.Nodes[2].bTasks = false;
    Idle.Nodes[1].Transitions = {To(TriggerFailed, ETarget::Failed)};
    const FResult Hidden = Check(Idle);
    TestTrue(TEXT("taskless: Chase is never selected"), Hidden.Unreached == TArray<int32>({2}));
    TestTrue(TEXT("taskless: Patrol's on-failed is dead"), HasDead(Hidden, 1, 0) && !Hidden.bFinishes);

    FProblem Loop = Tree({TEXT("A"), TEXT("B"), TEXT("C")}, true);
    Loop.Nodes[1].Transitions = {To(TriggerSucceeded, ETarget::State, 2)};
    Loop.Nodes[2].Transitions = {To(TriggerTick, ETarget::State, 3)};
    Loop.Nodes[3].Transitions = {To(TriggerTick, ETarget::State, 2), To(TriggerSucceeded | TriggerFailed, ETarget::State, 1)};
    const FResult Sink = Check(Loop);
    TestTrue(TEXT("loop: B and C are a sink, entered when A succeeds"), Sink.bSink && Sink.SinkPlay.Num() == 2 && Sink.SinkStates == TArray<int32>({0, 2}));
    TestTrue(TEXT("loop: C's completion transition is dead"), HasDead(Sink, 3, 1) && !HasDead(Sink, 3, 0));

    FProblem Picky = Tree({TEXT("Only")}, true);
    Picky.Nodes[1].bConditional = true;
    const FResult Stop = Check(Picky);
    TestTrue(TEXT("a conditional only child: the root's selection can fail"), Stop.bSelectionStop && Stop.SelectionStopPlay.Num() == 1);

    FProblem Linked = Tree({TEXT("Run")}, false);
    FNode& Sub = Linked.Nodes.AddDefaulted_GetRef();
    Sub.Name = TEXT("Sub");
    FNode& Work = Linked.Nodes.AddDefaulted_GetRef();
    Work.Name = TEXT("Work");
    Work.Parent = 2;
    Work.bTasks = true;
    Work.Transitions = {To(TriggerSucceeded, ETarget::Succeeded)};
    Linked.Nodes[2].Children.Add(3);
    Linked.Nodes[1].Link = 2;
    Linked.Nodes[1].Transitions = {To(TriggerSucceeded, ETarget::Succeeded)};
    const FResult Through = Check(Linked);
    TestTrue(TEXT("linked: Work runs under Run"), Through.Unreached.Num() == 0 && !Through.bTooDeep);
    TestTrue(TEXT("linked: the subtree's Succeeded completes Run, which stops the tree"),
             Through.bFinishes && Through.FinishPlay.Num() == 2 && Through.FinishPlay.Last().Contains(TEXT("succeeded")));

    FProblem Broken = Guard;
    Broken.Nodes[1].Children.Add(7);
    TestFalse(TEXT("a child out of range is refused"), Check(Broken).Error.IsEmpty());
    return true;
}
#endif
