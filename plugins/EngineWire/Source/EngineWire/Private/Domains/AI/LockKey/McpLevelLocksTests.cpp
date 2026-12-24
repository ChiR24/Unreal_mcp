// Copyright (c) 2025 EngineWire Contributors

#include "Domains/AI/LockKey/McpLevelLocks.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpLevelLocksTest, "EngineWire.AI.LockAndKey",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
// Two floors 50 cm apart in cells, either side of a door 100 cm thick at x 0 to 100: room 0 runs x -500 to -50, room
// 1 runs x 150 to 600; a ledge (room 2) stands 300 cm above room 1 at x 1000.
McpReach::FGraph LevelLocksTestGraph()
{
    McpReach::FGraph Graph;
    Graph.Cell = 50.0;
    Graph.GroupCount = 3;
    for (double X = -500.0; X <= 600.0; X += 50.0)
    {
        if (X > -50.0 && X < 150.0)
        {
            continue; // the door's collision: the capsule does not fit here
        }
        Graph.Feet.Add(FVector(X, 0.0, 0.0));
        Graph.Group.Add(X < 0.0 ? 0 : 1);
    }
    Graph.Feet.Add(FVector(1000.0, 0.0, 300.0));
    Graph.Group.Add(2);
    Graph.Out.SetNum(3);
    return Graph;
}
} // namespace

// Known answers. The door's sides are the rooms beside it, not the ledge above the floor's reach; one key in room 0
// and the goal in room 1 pose a door the player opens: take, open, through. A drop and a jump that join room 0 and
// room 1 both ways make the door lock nothing (bypassed); one that only drops from 0 into 1 leaves it a door. A goal
// the player stands nowhere near is in the room off the floor, which nothing reaches.
bool FMcpLevelLocksTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    McpReach::FGraph Graph = LevelLocksTestGraph();
    const TArray<FBox> Boxes = {FBox(FVector(0.0, -100.0, 0.0), FVector(100.0, 100.0, 220.0)),
                                FBox(FVector(5000.0, 0.0, 0.0), FVector(5100.0, 100.0, 220.0))};
    TArray<McpLevelLocks::FDoor> Doors = McpLevelLocks::DoorSides(Graph, Boxes, 34.0 + 1.5 * Graph.Cell, 88.0);
    TestEqual(TEXT("the door has two sides"), Doors[0].Sides, 2);
    TestTrue(TEXT("rooms 0 and 1"), Doors[0].Side == McpLevelLocks::ESide::Door &&
             ((Doors[0].A == 0 && Doors[0].B == 1) || (Doors[0].A == 1 && Doors[0].B == 0)));
    TestTrue(TEXT("a lock far from any floor stands nowhere"), Doors[1].Side == McpLevelLocks::ESide::Nowhere);

    TArray<int32> LockOf;
    McpLockKey::FProblem Problem = McpLevelLocks::Pose(Graph, Doors, {0, 0}, {false, false}, LockOf);
    TestEqual(TEXT("four rooms: three groups and the one off the floor"), Problem.NumRooms, 4);
    TestTrue(TEXT("only the door is a lock"), LockOf.Num() == 1 && LockOf[0] == 0);
    Problem.Keys = {{0, 0}};
    Problem.Goals = {1};
    McpLevelLocks::MarkBypassed(Problem, LockOf, Doors);
    TestTrue(TEXT("no passage around it: still a door"), Doors[0].Side == McpLevelLocks::ESide::Door);
    const McpLockKey::FResult Solved = McpLockKey::Solve(Problem);
    TestTrue(TEXT("playable: take, open, through"), Solved.bExhausted && Solved.GoalReached[0] && !Solved.bSoftLock &&
             Solved.Witness.Num() == 3 && Solved.Witness[2].Kind == McpLockKey::EStep::Through);

    Graph.Out[0].Add(1, {0, 12});
    TArray<McpLevelLocks::FDoor> OneWay = McpLevelLocks::DoorSides(Graph, Boxes, 34.0 + 1.5 * Graph.Cell, 88.0);
    McpLockKey::FProblem Drop = McpLevelLocks::Pose(Graph, OneWay, {0, 0}, {false, false}, LockOf);
    McpLevelLocks::MarkBypassed(Drop, LockOf, OneWay);
    TestTrue(TEXT("a drop one way only: still a door"), OneWay[0].Side == McpLevelLocks::ESide::Door);
    Graph.Out[1].Add(0, {12, 0});
    TArray<McpLevelLocks::FDoor> Round = McpLevelLocks::DoorSides(Graph, Boxes, 34.0 + 1.5 * Graph.Cell, 88.0);
    McpLockKey::FProblem Both = McpLevelLocks::Pose(Graph, Round, {0, 0}, {false, false}, LockOf);
    McpLevelLocks::MarkBypassed(Both, LockOf, Round);
    TestTrue(TEXT("both ways around it: bypassed"), Round[0].Side == McpLevelLocks::ESide::Bypassed);

    // Two goals behind two doors and one key a door spends: the reply does not call that playable.
    McpLockKey::FProblem Torn;
    Torn.NumRooms = 4;
    Torn.Locks = {{0, 1, 0, true}, {0, 2, 0, true}};
    Torn.Keys = {{0, 0}};
    Torn.Goals = {1, 2};
    McpLevelLocks::FSpec Spec;
    Spec.Locks.SetNum(2);
    Spec.Keys.SetNum(1);
    Spec.Goals.SetNum(2);
    const TSharedPtr<FJsonObject> Reply = MakeShared<FJsonObject>();
    const FString Said = McpLevelLocks::WriteReply(Spec, Doors, {0, 1}, Torn, McpLockKey::Solve(Torn), Graph, {TEXT("small")}, TEXT("Start"), false, Reply);
    TestEqual(TEXT("two goals no one play reaches: ") + Said, Reply->GetStringField(TEXT("verdict")), FString(TEXT("goal_unreachable")));

    Problem.Goals = {Graph.GroupCount};
    TestFalse(TEXT("a goal off the floor is never reached"), McpLockKey::Solve(Problem).GoalReached[0]);
    return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
