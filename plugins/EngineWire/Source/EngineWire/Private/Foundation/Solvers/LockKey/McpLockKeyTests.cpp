// Copyright (c) 2025 EngineWire Contributors

#include "Foundation/Solvers/LockKey/McpLockKey.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpLockKeyTest, "EngineWire.Foundation.Solvers.LockKey",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
// Rooms 0 (the start, holding the keys), 1 (a dead end behind lock 0) and 2 (the goal behind lock 1).
McpLockKey::FProblem TwoDoors(bool bConsumes, int32 Keys)
{
    McpLockKey::FProblem Problem;
    Problem.NumRooms = 3;
    Problem.Locks = {{0, 1, 7, bConsumes}, {0, 2, 7, bConsumes}};
    for (int32 Key = 0; Key < Keys; ++Key)
    {
        Problem.Keys.Add({0, 7});
    }
    Problem.Goals = {2};
    return Problem;
}

bool StepsAre(const TArray<McpLockKey::FStep>& Steps, const TArray<McpLockKey::EStep>& Kinds)
{
    if (Steps.Num() != Kinds.Num())
    {
        return false;
    }
    for (int32 Step = 0; Step < Steps.Num(); ++Step)
    {
        if (Steps[Step].Kind != Kinds[Step])
        {
            return false;
        }
    }
    return true;
}
} // namespace

// Known answers. One key, one door: the goal is reached by taking the key, opening the door and walking through. A
// door with no key for it leaves the goal unreached, and that is not a soft-lock. Two doors and one small key that
// each door spends: opening the dead end's door first strands the player, the shortest such play is take then open
// lock 0, and the goal is what is lost; with two keys, or keycards that are never spent, no order strands. A one-way
// drop into a pit strands the player too, by walking alone. A search cut short gives no soft-lock verdict.
bool FMcpLockKeyTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    McpLockKey::FProblem One;
    One.NumRooms = 2;
    One.Locks = {{0, 1, 3, false}};
    One.Keys = {{0, 3}};
    One.Goals = {1};
    const McpLockKey::FResult Plain = McpLockKey::Solve(One);
    TestTrue(TEXT("one key, one door: searched to the end"), Plain.bExhausted && Plain.Error.IsEmpty());
    TestTrue(TEXT("the goal is reached"), Plain.GoalReached[0] && !Plain.bSoftLock);
    TestTrue(TEXT("by take, open, through"), StepsAre(Plain.Witness, {McpLockKey::EStep::Take, McpLockKey::EStep::Open, McpLockKey::EStep::Through}));

    One.Keys.Reset();
    const McpLockKey::FResult NoKey = McpLockKey::Solve(One);
    TestTrue(TEXT("no key: the goal is not reached, the door never opens"), !NoKey.GoalReached[0] && !NoKey.LockOpened[0]);
    TestTrue(TEXT("and that is no soft-lock"), !NoKey.bSoftLock && NoKey.Witness.Num() == 0);

    const McpLockKey::FResult Spent = McpLockKey::Solve(TwoDoors(true, 1));
    TestTrue(TEXT("one small key, two doors: the goal can be reached"), Spent.GoalReached[0]);
    TestTrue(TEXT("but spending it on the dead end is a soft-lock"), Spent.bSoftLock);
    TestTrue(TEXT("the shortest: take the key, open lock 0"),
             StepsAre(Spent.SoftLockTrace, {McpLockKey::EStep::Take, McpLockKey::EStep::Open}) && Spent.SoftLockTrace.Last().Index == 0);
    TestTrue(TEXT("and the goal is what is lost"), Spent.SoftLockMissing.Num() == 1 && Spent.SoftLockMissing[0] == 0);

    TestFalse(TEXT("two small keys: no order strands"), McpLockKey::Solve(TwoDoors(true, 2)).bSoftLock);
    TestFalse(TEXT("keycards are never spent: no order strands"), McpLockKey::Solve(TwoDoors(false, 1)).bSoftLock);

    // A goal behind each door and one small key: each goal can be reached, no one play reaches both. With two keys one does.
    McpLockKey::FProblem Torn = TwoDoors(true, 1);
    Torn.Goals = {1, 2};
    const McpLockKey::FResult Either = McpLockKey::Solve(Torn);
    TestTrue(TEXT("each goal can be reached on its own"), Either.bExhausted && Either.GoalReached[0] && Either.GoalReached[1]);
    TestTrue(TEXT("no one play reaches both, which is no soft-lock"), !Either.bAllGoals && !Either.bSoftLock && Either.Witness.Num() == 0);
    Torn = TwoDoors(true, 2);
    Torn.Goals = {1, 2};
    TestTrue(TEXT("with two keys one play reaches both"), McpLockKey::Solve(Torn).bAllGoals);

    McpLockKey::FProblem Pit = TwoDoors(false, 1);
    Pit.NumRooms = 4;
    Pit.Passages = {{0, 3}};
    const McpLockKey::FResult Drop = McpLockKey::Solve(Pit);
    TestTrue(TEXT("a one-way drop into a pit is a soft-lock"), Drop.bSoftLock && StepsAre(Drop.SoftLockTrace, {McpLockKey::EStep::Take, McpLockKey::EStep::Walk}));
    TestEqual(TEXT("reached by walking into the pit"), Drop.SoftLockTrace.Last().Room, 3);

    McpLockKey::FProblem Short = TwoDoors(true, 1);
    Short.MaxStates = 1;
    const McpLockKey::FResult Cut = McpLockKey::Solve(Short);
    TestTrue(TEXT("a search cut short says so and gives no soft-lock verdict"), !Cut.bExhausted && !Cut.bSoftLock);

    McpLockKey::FProblem NoGoal = One;
    NoGoal.Goals.Reset();
    TestFalse(TEXT("a level with no goal is refused"), McpLockKey::Solve(NoGoal).Error.IsEmpty());
    return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
