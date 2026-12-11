// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Blueprint/Slice/McpSlicePlace.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpSlicePlaceTest, "EngineWire.Blueprint.VerticalSlice.Place", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpSlice {
namespace {

// Three rooms in a row, 1000 cm apart, joined by doors 0-1 and 1-2; three spots in each, 300 cm apart.
Place::FInput Row(int32 FirstType, int32 SecondType, bool bConsumes) {
  Place::FInput In;
  In.Level.NumRooms = 4; // and the room off the graph
  In.Level.Start = 0;
  In.Level.Locks = {{0, 1, FirstType, bConsumes}, {1, 2, SecondType, bConsumes}};
  for (int32 Room = 0; Room < 3; ++Room) {
    for (int32 K = 0; K < 3; ++K) In.Spots.Add({FIntVector(Room * 1000 + 200 + K * 300, 0, 0), Room});
  }
  In.Spacing = 200.0;
  In.Budget = 10.0;
  return In;
}

Place::FItem Item(const Place::FInput &In, EKindOf Kind, int32 Type, int32 HomeRoom, TArray<int32> Rooms = {0, 1, 2}) {
  Place::FItem Out;
  Out.Kind = Kind;
  Out.KeyType = Type;
  Out.Home = FIntVector(HomeRoom * 1000 + 500, 0, 0);
  for (int32 S = 0; S < In.Spots.Num(); ++S) {
    if (Rooms.Contains(In.Spots[S].Room)) Out.Domain.Add(S);
  }
  return Out;
}
} // namespace
} // namespace McpSlice

bool FMcpSlicePlaceTest::RunTest(const FString &Parameters) {
  // Inside the test only: at file scope it would reach every file built in the same unit.
  using namespace McpSlice;
  // Keys of two types, both asked home in the last room: each must go where its door can still be reached.
  {
    Place::FInput In = Row(0, 1, false);
    In.Items = {Item(In, EKindOf::Key, 0, 2), Item(In, EKindOf::Key, 1, 2), Item(In, EKindOf::Goal, INDEX_NONE, 2, {2})};
    const Place::FOutput Out = Place::Solve(In);
    if (!TestTrue(TEXT("two door types placed"), Out.bPlaced)) {
      AddError(Out.Why);
      return false;
    }
    TestEqual(TEXT("the first key before the first door"), In.Spots[Out.Chosen[0]].Room, 0);
    TestEqual(TEXT("the second key as near home as its door allows"), In.Spots[Out.Chosen[1]].Room, 1);
    TestEqual(TEXT("the goal in the last room"), In.Spots[Out.Chosen[2]].Room, 2);
    TestTrue(TEXT("the play reaches the goal"), !Out.Play.GoalReached.Contains(false) && !Out.Play.bSoftLock);
  }
  // Two keys one door type spends: the second must not lie behind the second door. The static condition only asks
  // one key before the first door, so the play finds the rest and cuts it.
  {
    Place::FInput In = Row(0, 0, true);
    In.Items = {Item(In, EKindOf::Key, 0, 2), Item(In, EKindOf::Key, 0, 2), Item(In, EKindOf::Goal, INDEX_NONE, 2, {2})};
    const Place::FOutput Out = Place::Solve(In);
    if (!TestTrue(TEXT("spent keys placed"), Out.bPlaced)) {
      AddError(Out.Why);
      return false;
    }
    TestTrue(TEXT("the play cut a layout that strands the player"), Out.Cuts >= 1);
    TestTrue(TEXT("no key behind the door it opens"), In.Spots[Out.Chosen[0]].Room < 2 && In.Spots[Out.Chosen[1]].Room < 2);
    for (int32 I = 0; I < 3; ++I) {
      for (int32 J = I + 1; J < 3; ++J) TestTrue(TEXT("items spaced apart"), FMath::Abs(In.Spots[Out.Chosen[I]].At.X - In.Spots[Out.Chosen[J]].At.X) >= 200);
    }
  }
  // One spent key for two doors: no layout plays, and the loop proves it.
  {
    Place::FInput In = Row(0, 0, true);
    In.Items = {Item(In, EKindOf::Key, 0, 0), Item(In, EKindOf::Goal, INDEX_NONE, 2, {2})};
    const Place::FOutput Out = Place::Solve(In);
    TestTrue(TEXT("one key for two spending doors cannot play"), !Out.bPlaced && Out.bInfeasible);
  }
  // Far from the start: the treasure goes to the farthest spot it may take.
  {
    Place::FInput In = Row(0, 1, false);
    In.Level.Locks.Reset();
    In.Level.Passages = {{0, 1}, {1, 0}, {1, 2}, {2, 1}}; // open archways
    In.Items = {Item(In, EKindOf::Treasure, INDEX_NONE, 0)};
    In.Items[0].bFar = true;
    const Place::FOutput Out = Place::Solve(In);
    TestTrue(TEXT("placed far"), Out.bPlaced && Out.Chosen.Num() == 1 && Out.Chosen[0] == In.Spots.Num() - 1);
  }
  return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpSlicePlaceSolverTest, "EngineWire.Blueprint.VerticalSlice.Place.Solver",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Known answers: unsent, place's spacing is 200 cm, its budget 8 s and its seed 1; a spacing past 100000 cm, a budget
// past 60 s and a seed that is no 32-bit whole number are each refused, never clamped or cast.
bool FMcpSlicePlaceSolverTest::RunTest(const FString &Parameters) {
  const auto Read = [](const TCHAR *Field, double Value, McpSlice::FPlaceJob &Job) {
    const TSharedPtr<FJsonObject> Place = MakeShared<FJsonObject>();
    if (Field) Place->SetNumberField(Field, Value);
    FString Why;
    return McpSlice::ReadSolver(Place, Job, Why);
  };
  McpSlice::FPlaceJob Job;
  TestTrue(TEXT("unsent reads the defaults"), Read(nullptr, 0.0, Job) && Job.Spacing == 200.0 && Job.Budget == 8.0 && Job.Seed == 1);
  TestTrue(TEXT("a seed in range reads as sent"), Read(TEXT("seed"), -7.0, Job) && Job.Seed == -7);
  TestFalse(TEXT("a spacing past 100000 cm is refused"), Read(TEXT("spacingCm"), 1.0e300, Job));
  TestFalse(TEXT("a budget past 60 s is refused"), Read(TEXT("budgetSeconds"), 61.0, Job));
  TestFalse(TEXT("a seed past 32 bits is refused"), Read(TEXT("seed"), 1099511627776.0, Job));
  TestFalse(TEXT("a fractional seed is refused"), Read(TEXT("seed"), 1.5, Job));
  return true;
}
#endif
