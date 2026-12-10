// Copyright (c) 2025 EngineWire Contributors

#include "Domains/AI/Reach/McpReachGraph.h"
#include "Domains/Character/Envelope/McpCamEnvelope.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpCamEnvelopeTest, "EngineWire.Character.CameraEnvelope", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// What an envelope holds to: coverage of uncrushed views, no hidden pawn or clipping camera, few pops; and the options
// a request clamps.
bool FMcpCamEnvelopeTest::RunTest(const FString &Parameters) {
  (void)Parameters;
  using namespace McpCamEnvelope;
  FOptions O;
  FTally T;
  T.Views = 100;
  T.PopPairs = 100;
  TestTrue(TEXT("a clean tally holds"), T.Holds(O));
  T.Crushed = 10;
  TestTrue(TEXT("ninety percent kept holds at 0.9"), T.Holds(O));
  T.Crushed = 11;
  TestFalse(TEXT("eighty-nine does not"), T.Holds(O));
  T.Crushed = 0;
  T.Occluded = 1;
  TestFalse(TEXT("one hidden view fails"), T.Holds(O));
  T.Occluded = 0;
  T.Pops = 6;
  TestFalse(TEXT("pops past one in twenty fail"), T.Holds(O));
  FTally None;
  TestFalse(TEXT("no views is no envelope"), None.Holds(O));

  const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
  Payload->SetArrayField(TEXT("pitches"), {MakeShared<FJsonValueNumber>(-120), MakeShared<FJsonValueNumber>(10)});
  Payload->SetNumberField(TEXT("yaws"), 1000);
  Payload->SetNumberField(TEXT("minArmFraction"), 0);
  const FOptions Read = OptionsOf(Payload);
  TestTrue(TEXT("pitches clamped"), Read.Pitches.Num() == 2 && Read.Pitches[0] == -89.0 && Read.Pitches[1] == 10.0);
  TestTrue(TEXT("yaws and fraction clamped"), Read.Yaws == 64 && Read.MinFraction == 0.05);

  // The surfaces judged: those a move from the start reaches; every one when no start is named, or when the time ran
  // out before every jump was tried (a surface no jump was found to may still be reached).
  McpReach::FGraph Graph;
  Graph.Feet = {FVector(0.0), FVector(1000.0, 0.0, 0.0)};
  Graph.Group = {0, 1};
  Graph.GroupCount = 2;
  Graph.Out.SetNum(2);
  TestTrue(TEXT("a surface no move reaches is left out"), Reached(Graph, {0}) == TArray<bool>({true, false}));
  TestTrue(TEXT("with no start, every surface"), Reached(Graph, {}) == TArray<bool>({true, true}));
  Graph.bBudget = true;
  TestTrue(TEXT("with the time run out, every surface"), Reached(Graph, {0}) == TArray<bool>({true, true}));
  Graph.bBudget = false;
  Graph.Out[0].Add(1, McpReach::FJump{0, 1});
  TestTrue(TEXT("a jump found reaches it"), Reached(Graph, {0}) == TArray<bool>({true, true}));
  return true;
}
#endif
