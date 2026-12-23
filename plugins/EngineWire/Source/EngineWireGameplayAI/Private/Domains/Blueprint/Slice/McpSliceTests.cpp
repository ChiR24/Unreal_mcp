// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Blueprint/Slice/McpSlice.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpSliceTest, "EngineWire.Blueprint.VerticalSlice.KnownAnswers",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace {
McpSlice::FTouch Only(const McpSlice::FSpec &Spec, McpSlice::EKindOf Kind, int32 Index) {
  McpSlice::FTouch T;
  T.Keys.Init(false, Spec.Keys.Num());
  T.Locks.Init(false, Spec.Locks.Num());
  T.Goals.Init(false, Spec.Goals.Num());
  T.Treasures.Init(false, Spec.Treasures.Num());
  TArray<bool> &Set = Kind == McpSlice::EKindOf::Key ? T.Keys : Kind == McpSlice::EKindOf::Lock ? T.Locks : Kind == McpSlice::EKindOf::Goal ? T.Goals : T.Treasures;
  Set[Index] = true;
  return T;
}
} // namespace

// A red keycard (held) opens two red doors; a small brass key is spent on its one door. Doors stay shut without their
// key; one touch takes a key and opens the door beside it in that order; the win waits for every goal and, when
// required, every treasure. The spec survives storing.
bool FMcpSliceTest::RunTest(const FString &Parameters) {
  (void)Parameters;
  using namespace McpSlice;
  FSpec Spec;
  Spec.Types = {TEXT("red"), TEXT("brass")};
  Spec.Keys = {{nullptr, TEXT("Card"), 0}, {nullptr, TEXT("Brass"), 1}};
  Spec.Locks = {{nullptr, TEXT("DoorA"), 0}, {nullptr, TEXT("DoorB"), 0}, {nullptr, TEXT("Gate"), 1, true}};
  Spec.Goals = {{nullptr, TEXT("Exit")}, {nullptr, TEXT("Shrine")}};
  Spec.Treasures = {{nullptr, TEXT("Gem")}};
  FState S = Initial(Spec);
  Step(Spec, Only(Spec, EKindOf::Lock, 0), S);
  TestFalse(TEXT("a door stays shut without its key"), S.Opened[0]);
  Step(Spec, Only(Spec, EKindOf::Key, 0), S);
  Step(Spec, Only(Spec, EKindOf::Lock, 0), S);
  Step(Spec, Only(Spec, EKindOf::Lock, 1), S);
  TestTrue(TEXT("a held keycard opens both red doors"), S.Opened[0] && S.Opened[1] && S.Held[0] == 1);
  Step(Spec, Only(Spec, EKindOf::Lock, 2), S);
  TestFalse(TEXT("the red card does not open the brass gate"), S.Opened[2]);
  FTouch Both = Only(Spec, EKindOf::Key, 1);
  Both.Locks[2] = true;
  Step(Spec, Both, S);
  TestTrue(TEXT("taken and spent in one touch"), S.Taken[1] && S.Opened[2] && S.Held[1] == 0);
  Step(Spec, Only(Spec, EKindOf::Goal, 0), S);
  TestFalse(TEXT("one goal of two is no win"), S.bWon);
  Step(Spec, Only(Spec, EKindOf::Goal, 1), S);
  TestTrue(TEXT("every goal wins"), S.bWon);

  Spec.bRequireTreasures = true;
  FState T = Initial(Spec);
  Step(Spec, Only(Spec, EKindOf::Goal, 0), T);
  Step(Spec, Only(Spec, EKindOf::Goal, 1), T);
  TestFalse(TEXT("a required treasure holds the win back"), T.bWon);
  Step(Spec, Only(Spec, EKindOf::Treasure, 0), T);
  Step(Spec, Only(Spec, EKindOf::Treasure, 0), T);
  TestTrue(TEXT("then wins, the treasure counted once"), T.bWon && T.Score == 1);

  FString Why;
  TestTrue(TEXT("a state is itself"), Same(Spec, T, T, Why));
  FState Off = T;
  Off.Held[1] = 3;
  TestFalse(TEXT("a different count is caught"), Same(Spec, T, Off, Why) || !Why.Contains(TEXT("brass")));
  FSpec Back;
  TestTrue(TEXT("stored and parsed"), Parse(Store(Spec), Back, Why));
  TestTrue(TEXT("the same spec"), Back.Types == Spec.Types && Back.Locks.Num() == 3 && Back.Locks[2].bConsumes && Back.Locks[2].Type == 1 &&
                                      Back.Goals[1].Name == TEXT("Shrine") && Back.bRequireTreasures);
  TestFalse(TEXT("a type out of range is refused"), Parse(TEXT("{\"types\":[],\"keys\":[{\"name\":\"K\",\"type\":0,\"consumes\":false}],\"locks\":[],\"goals\":[],\"treasures\":[]}"), Back, Why));
  return true;
}
#endif
