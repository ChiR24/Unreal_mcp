// Copyright (c) 2025 EngineWire Contributors

#include "Domains/AI/Quests/McpQuestGraph.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpQuestGraphTest, "EngineWire.AI.QuestGraph",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
McpQuestGraph::FQuest Quest(const TCHAR* Name, TArray<int32> Requires, TArray<int32> Grants, TArray<int32> Forbids = {}, TArray<int32> Revokes = {})
{
    McpQuestGraph::FQuest Out;
    Out.Name = Name;
    Out.Requires = MoveTemp(Requires);
    Out.Grants = MoveTemp(Grants);
    Out.Forbids = MoveTemp(Forbids);
    Out.Revokes = MoveTemp(Revokes);
    return Out;
}
} // namespace

// Known answers. Facts 0 red favour, 1 blue favour, 2 the key. A chain (meet: grants the key; open: requires it) is
// finishable in every play. Two factions where siding with red forbids blue and the main quest needs blue: main is
// reachable (side with blue, then main) yet soft-locked by siding with red first. A quest needing a fact nothing grants
// is unreachable. A quest that revokes the key before the one needing it is done soft-locks that one. A repeatable
// trade that needs the key is judged by whether it stays open: revoking the key strands it too.
bool FMcpQuestGraphTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    McpQuestGraph::FProblem Chain;
    Chain.Facts = {TEXT("red"), TEXT("blue"), TEXT("key")};
    Chain.Quests = {Quest(TEXT("meet"), {}, {2}), Quest(TEXT("open"), {2}, {})};
    const McpQuestGraph::FResult Plain = McpQuestGraph::Check(Chain);
    TestTrue(TEXT("chain: searched to the end"), Plain.Error.IsEmpty() && Plain.bExhausted);
    TestTrue(TEXT("open is reachable by meet, open"), Plain.Quests[1].bReachable && Plain.Quests[1].Witness == TArray<int32>({0, 1}));
    TestTrue(TEXT("and never soft-locked"), !Plain.Quests[0].bSoftLock && !Plain.Quests[1].bSoftLock);

    McpQuestGraph::FProblem Factions = Chain;
    Factions.Quests = {Quest(TEXT("side red"), {}, {0}, {1}), Quest(TEXT("side blue"), {}, {1}, {0}), Quest(TEXT("main"), {1}, {})};
    Factions.Quests[0].bRequired = false;
    Factions.Quests[1].bRequired = false;
    const McpQuestGraph::FResult Sides = McpQuestGraph::Check(Factions);
    TestTrue(TEXT("main is reachable: side blue, main"), Sides.Quests[2].bReachable && Sides.Quests[2].Witness == TArray<int32>({1, 2}));
    TestTrue(TEXT("but siding with red first strands it"), Sides.Quests[2].bSoftLock && Sides.Quests[2].SoftLock == TArray<int32>({0}));

    McpQuestGraph::FProblem Missing = Chain;
    Missing.Quests = {Quest(TEXT("needs red"), {0}, {})};
    TestFalse(TEXT("a fact nothing grants: unreachable"), McpQuestGraph::Check(Missing).Quests[0].bReachable);

    McpQuestGraph::FProblem Revoke = Chain;
    Revoke.Quests = {Quest(TEXT("meet"), {}, {2}), Quest(TEXT("lose key"), {2}, {}, {}, {2}), Quest(TEXT("open"), {2}, {})};
    Revoke.Quests.Add(Quest(TEXT("trade"), {2}, {}));
    Revoke.Quests[3].bRepeatable = true;
    const McpQuestGraph::FResult Lost = McpQuestGraph::Check(Revoke);
    TestTrue(TEXT("losing the key strands open: meet, lose key"), Lost.Quests[2].bSoftLock && Lost.Quests[2].SoftLock == TArray<int32>({0, 1}));
    TestTrue(TEXT("and the repeatable trade too"), Lost.Quests[3].bReachable && Lost.Quests[3].bSoftLock);

    McpQuestGraph::FProblem Bad = Chain;
    Bad.Quests = {Quest(TEXT("bad"), {7}, {})};
    TestFalse(TEXT("a fact out of range is refused"), McpQuestGraph::Check(Bad).Error.IsEmpty());
    return true;
}
#endif
