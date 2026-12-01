// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Interaction/Dialogue/McpDialogueGraph.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDialogueGraphTest, "EngineWire.Interaction.DialogueGraph",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
McpDialogueGraph::FChoice To(int32 Next, TArray<int32> Requires = {}, TArray<int32> Sets = {}, TArray<int32> Forbids = {})
{
    McpDialogueGraph::FChoice Choice;
    Choice.Next = Next;
    Choice.Requires = MoveTemp(Requires);
    Choice.Sets = MoveTemp(Sets);
    Choice.Forbids = MoveTemp(Forbids);
    return Choice;
}

McpDialogueGraph::FNode Node(const TCHAR* Id, TArray<McpDialogueGraph::FChoice> Choices, bool bEnd = false)
{
    McpDialogueGraph::FNode Out;
    Out.Id = Id;
    Out.Choices = MoveTemp(Choices);
    Out.bEnd = bEnd;
    return Out;
}
} // namespace

// Known answers. Flag 0 is "paid". Greet (0) offers Bribe (to 1, only if paid) and Leave (ends); Bribe's node (1) says
// thanks and ends. With paid never set, node 1 is unreached and so is its ending; with paid free (the rest of the game
// may have set it), every node is reached. A node whose only choice needs paid while paid is forbidden is a dead end,
// reached by greet's first choice. Two nodes that only lead to each other are a trap the player cannot leave.
bool FMcpDialogueGraphTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    McpDialogueGraph::FProblem Bribe;
    Bribe.Flags = {TEXT("paid")};
    Bribe.Nodes = {Node(TEXT("greet"), {To(1, {0}), To(INDEX_NONE)}), Node(TEXT("thanks"), {})};
    const McpDialogueGraph::FResult Never = McpDialogueGraph::Check(Bribe);
    TestTrue(TEXT("paid never set: searched, node 1 unreached"), Never.Error.IsEmpty() && Never.bExhausted && Never.Unreached == TArray<int32>({1}));
    TestTrue(TEXT("its ending too"), Never.UnreachedEndings == TArray<int32>({1}) && Never.DeadEnds == 0 && !Never.bTrap);

    Bribe.FreeFlags = {0};
    const McpDialogueGraph::FResult Free = McpDialogueGraph::Check(Bribe);
    TestTrue(TEXT("paid free: every node reached"), Free.Unreached.Num() == 0);
    TestTrue(TEXT("the end node is the one ending, not greet for its choice that ends"), Free.Endings == TArray<int32>({1}));

    McpDialogueGraph::FProblem Hang;
    Hang.Flags = {TEXT("paid")};
    Hang.Nodes = {Node(TEXT("greet"), {To(1), To(INDEX_NONE)}), Node(TEXT("demand"), {To(INDEX_NONE, {0})})};
    const McpDialogueGraph::FResult Dead = McpDialogueGraph::Check(Hang);
    TestTrue(TEXT("a node whose only choice is never shown hangs"), Dead.DeadEnds == 1 && Dead.DeadEndNode == 1);
    TestTrue(TEXT("reached by greet's first choice"), Dead.DeadEnd.Num() == 1 && Dead.DeadEnd[0].Node == 0 && Dead.DeadEnd[0].Choice == 0);

    McpDialogueGraph::FProblem Loop;
    Loop.Nodes = {Node(TEXT("a"), {To(1), To(2)}), Node(TEXT("b"), {To(2)}), Node(TEXT("c"), {To(1)}), Node(TEXT("bye"), {})};
    const McpDialogueGraph::FResult Round = McpDialogueGraph::Check(Loop);
    TestTrue(TEXT("b and c only lead to each other: a trap"), Round.bTrap && Round.DeadEnds == 0);
    TestTrue(TEXT("and bye is unreached"), Round.Unreached == TArray<int32>({3}) && Round.UnreachedEndings == TArray<int32>({3}));

    McpDialogueGraph::FProblem Bad = Loop;
    Bad.Nodes[0].Choices[0].Next = 9;
    TestFalse(TEXT("a choice to a node out of range is refused"), McpDialogueGraph::Check(Bad).Error.IsEmpty());
    return true;
}
#endif
