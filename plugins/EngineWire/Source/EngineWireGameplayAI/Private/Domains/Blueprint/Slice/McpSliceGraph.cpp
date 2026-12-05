// Copyright (c) 2025 EngineWire Contributors
// The director's event graph.
//   BeginPlay -> Set Timer by Event (0.1 s, looping) on a matching event SliceTick.
//   SliceTick: while not Done, DirectorStep at the player pawn; once Won: Done, "Level complete!", OnSliceWon, and after
//   3 s NextLevel when one is set. Past TimeLimit (when above 0) without the win: Done, "Out of time", OnSliceLost, and
//   after 3 s the level restarts.
#include "Domains/Blueprint/Slice/McpSlice.h"
#include "Domains/Blueprint/Slice/McpSliceSteps.h"

namespace McpSlice {
namespace {
// Done, a line, the dispatcher; returns the exec after them.
FString Finish(McpRecipeSteps::FSteps &G, const FString &P, const FString &From, const FString &Line, const FString &Dispatcher) {
  G.Node(P + TEXT("Done"), TEXT("VariableSet"), TEXT("Done"), FString(), {{TEXT("Done"), TEXT("true")}});
  G.Call(P + TEXT("Say"), TEXT("SliceSay"), FString(), {{TEXT("Text"), Line}});
  G.Node(P + TEXT("Tell"), TEXT("CallDelegate"), Dispatcher);
  G.Call(P + TEXT("Wait"), TEXT("Delay"), McpRecipeSteps::SystemLib, {{TEXT("Duration"), TEXT("3.0")}});
  FString Exec = G.Then(From, P + TEXT("Done"));
  Exec = G.Then(Exec, P + TEXT("Say"));
  return G.Then(Exec, P + TEXT("Tell"));
}
} // namespace

TArray<TSharedPtr<FJsonValue>> EventGraph() {
  using namespace McpRecipeSteps;
  FSteps G;
  G.Call(TEXT("sgTimer"), TEXT("K2_SetTimerDelegate"), SystemLib, {{TEXT("Time"), TEXT("0.1")}, {TEXT("bLooping"), TEXT("true")}});
  const TSharedPtr<FJsonObject> Tick = G.Node(TEXT("sgTick"), TEXT("CreateDelegate"), TEXT("K2_SetTimerDelegate"), SystemLib);
  Tick->SetStringField(TEXT("pinName"), TEXT("Delegate"));
  Tick->SetStringField(TEXT("eventName"), TEXT("SliceTick"));
  G.Link(TEXT("$sgTick.OutputDelegate"), TEXT("$sgTimer.Delegate"));
  G.Then(TEXT("$sdBegin.then"), TEXT("sgTimer"));

  // While the slice runs, the director steps at the pawn.
  G.Call(TEXT("sgLive"), TEXT("Not_PreBool"), MathLib);
  G.Link(G.Get(TEXT("sgDoneGet"), TEXT("Done")), TEXT("$sgLive.A"));
  G.Node(TEXT("sgIfLive"), TEXT("Branch"));
  G.Link(TEXT("$sgLive.ReturnValue"), TEXT("$sgIfLive.Condition"));
  G.Link(TEXT("$sgTick_event.then"), TEXT("$sgIfLive.execute"));
  G.Call(TEXT("sgPawn"), TEXT("GetPlayerPawn"), StaticsLib, {{TEXT("PlayerIndex"), TEXT("0")}});
  G.Call(TEXT("sgHas"), TEXT("IsValid"), SystemLib);
  G.Node(TEXT("sgIfPawn"), TEXT("Branch"));
  G.Link(TEXT("$sgPawn.ReturnValue"), TEXT("$sgHas.Object"));
  G.Link(TEXT("$sgHas.ReturnValue"), TEXT("$sgIfPawn.Condition"));
  G.Link(TEXT("$sgIfLive.then"), TEXT("$sgIfPawn.execute"));
  G.Call(TEXT("sgWhere"), TEXT("K2_GetActorLocation"), ActorClass);
  G.Call(TEXT("sgStep"), TEXT("DirectorStep"), FString());
  G.Link(TEXT("$sgPawn.ReturnValue"), TEXT("$sgWhere.self"));
  G.Link(TEXT("$sgWhere.ReturnValue"), TEXT("$sgStep.At"));
  G.Then(TEXT("$sgIfPawn.then"), TEXT("sgStep"));

  // The win.
  G.Node(TEXT("sgIfWon"), TEXT("Branch"));
  G.Link(G.Get(TEXT("sgWonGet"), TEXT("Won")), TEXT("$sgIfWon.Condition"));
  G.Link(TEXT("$sgStep.then"), TEXT("$sgIfWon.execute"));
  const FString Won = Finish(G, TEXT("sgw"), TEXT("$sgIfWon.then"), TEXT("Level complete!"), TEXT("OnSliceWon"));
  G.Call(TEXT("sgEmpty"), TEXT("IsEmpty"), StringLib);
  G.Call(TEXT("sgSome"), TEXT("Not_PreBool"), MathLib);
  G.Node(TEXT("sgIfNext"), TEXT("Branch"));
  const FString Next = G.Get(TEXT("sgNextGet"), TEXT("NextLevel"));
  G.Link(Next, TEXT("$sgEmpty.InString"));
  G.Link(TEXT("$sgEmpty.ReturnValue"), TEXT("$sgSome.A"));
  G.Link(TEXT("$sgSome.ReturnValue"), TEXT("$sgIfNext.Condition"));
  G.Link(Won, TEXT("$sgIfNext.execute"));
  G.Call(TEXT("sgName"), TEXT("Conv_StringToName"), StringLib);
  G.Call(TEXT("sgOpen"), TEXT("OpenLevel"), StaticsLib);
  G.Link(Next, TEXT("$sgName.InString"));
  G.Link(TEXT("$sgName.ReturnValue"), TEXT("$sgOpen.LevelName"));
  G.Then(G.Then(TEXT("$sgIfNext.then"), TEXT("sgwWait")), TEXT("sgOpen"));

  // The time limit, checked whenever the slice has not been won.
  G.Call(TEXT("sgLimited"), TEXT("Greater_DoubleDouble"), MathLib, {{TEXT("B"), TEXT("0.0")}});
  G.Call(TEXT("sgNow"), TEXT("GetTimeSeconds"), StaticsLib);
  G.Call(TEXT("sgPast"), TEXT("GreaterEqual_DoubleDouble"), MathLib);
  G.Call(TEXT("sgLate"), TEXT("BooleanAND"), MathLib);
  G.Node(TEXT("sgIfLate"), TEXT("Branch"));
  const FString Limit = G.Get(TEXT("sgLimitGet"), TEXT("TimeLimit"));
  G.Link(Limit, TEXT("$sgLimited.A"));
  G.Link(TEXT("$sgNow.ReturnValue"), TEXT("$sgPast.A"));
  G.Link(Limit, TEXT("$sgPast.B"));
  G.Link(TEXT("$sgLimited.ReturnValue"), TEXT("$sgLate.A"));
  G.Link(TEXT("$sgPast.ReturnValue"), TEXT("$sgLate.B"));
  G.Link(TEXT("$sgLate.ReturnValue"), TEXT("$sgIfLate.Condition"));
  G.Link(TEXT("$sgIfPawn.else"), TEXT("$sgIfLate.execute"));
  G.Link(TEXT("$sgIfWon.else"), TEXT("$sgIfLate.execute"));
  const FString Lost = Finish(G, TEXT("sgl"), TEXT("$sgIfLate.then"), TEXT("Out of time"), TEXT("OnSliceLost"));
  G.Call(TEXT("sgRestart"), TEXT("ExecuteConsoleCommand"), SystemLib, {{TEXT("Command"), TEXT("RestartLevel")}});
  G.Then(G.Then(Lost, TEXT("sglWait")), TEXT("sgRestart"));
  return G.Out;
}
} // namespace McpSlice
