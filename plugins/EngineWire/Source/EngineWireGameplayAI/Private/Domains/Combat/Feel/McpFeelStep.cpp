// Copyright (c) 2025 EngineWire Contributors
// CombatStep(Input): McpFeel::Step in plain nodes, one 60 Hz frame of the moveset.
//   A press (Input >= 0) is buffered. In a hit pause the pause counts down (FeelUnfreeze at its end) and nothing else
//   moves. Otherwise a move advances a frame: past its last frame it ends; inside its cancel window a buffered input
//   with a chain starts that move. From idle a buffered input starts its own move. On an active frame the move strikes.
//   The buffer ages and runs out; the camera trauma decays.
// Array reads stand behind the branches that make their index valid, since a Blueprint's pure nodes are all evaluated.
#include "Domains/Combat/Feel/McpFeel.h"
#include "Domains/Combat/Feel/McpFeelVars.h"
#include "Domains/Combat/Feel/McpFeelWriter.h"

namespace McpFeel {
namespace {
FString Decay(McpRecipeSteps::FWriter &W) {
  const FString Drop = W.Op(TEXT("Multiply_DoubleDouble"), W.Get(Vars::ShakeDecay), FString::Printf(TEXT("%.17g"), StepSeconds));
  return W.Op(TEXT("FMax"), TEXT("0.0"), W.Op(TEXT("Subtract_DoubleDouble"), W.Get(Vars::Trauma), Drop));
}

FString AtLeast(McpRecipeSteps::FWriter &W, const FString &Value, const FString &Than) { return W.Op(TEXT("GreaterEqual_IntInt"), Value, Than); }
FString All(McpRecipeSteps::FWriter &W, std::initializer_list<FString> Conditions) {
  FString Out;
  for (const FString &C : Conditions) {
    Out = Out.IsEmpty() ? C : W.Op(TEXT("BooleanAND"), Out, C);
  }
  return Out;
}
} // namespace

McpRecipeSteps::FSteps StepFunction(const FSpec &Spec) {
  using namespace McpRecipeSteps;
  (void)Spec;
  FWriter W(TEXT("cs"), TEXT("$fcs.then"));
  const FString Input = TEXT("$fcs.Input");

  // The press.
  FString Skip = W.If(AtLeast(W, Input, TEXT("0")));
  W.Set(Vars::Buffered, Input);
  W.Set(Vars::BufferAge, TEXT("0"));
  W.Open.Add(Skip);

  // The hit pause.
  const FString Running = W.If(W.Op(TEXT("Greater_IntInt"), W.Get(Vars::Freeze), TEXT("0")));
  W.Set(Vars::Freeze, W.Op(TEXT("Subtract_IntInt"), W.Get(Vars::Freeze), TEXT("1")));
  Skip = W.If(W.Op(TEXT("EqualEqual_IntInt"), W.Get(Vars::Freeze), TEXT("0")));
  W.Call(TEXT("FeelUnfreeze"), FString(), {});
  W.Open.Add(Skip);
  W.Set(Vars::Trauma, Decay(W));
  W.Open = {Running};

  // A move advances, ends, or cancels into its chain.
  const FString Move = W.Get(Vars::Move);
  Skip = W.If(AtLeast(W, Move, TEXT("0")));
  W.Add(Vars::Frame, TEXT("1"));
  const FString Frame = W.Get(Vars::Frame);
  const FString Total = W.Op(TEXT("Add_IntInt"), W.Op(TEXT("Add_IntInt"), W.At(Vars::Startup, Move), W.At(Vars::Active, Move)), W.At(Vars::Recovery, Move));
  const FString Within = W.If(AtLeast(W, Frame, Total));
  W.Set(Vars::Move, TEXT("-1"));
  W.Set(Vars::Frame, TEXT("0"));
  const TArray<FString> Ended = W.Open;
  W.Open = {Within};
  const FString Buffered = W.Get(Vars::Buffered);
  const FString NoCancel = W.If(All(W, {AtLeast(W, Buffered, TEXT("0")), AtLeast(W, Frame, W.At(Vars::CancelFrom, Move)),
                                       W.Op(TEXT("LessEqual_IntInt"), Frame, W.At(Vars::CancelTo, Move))}));
  const FString Inputs = W.Pure(TEXT("Array_Length"), ArrayLib, {{TEXT("TargetArray"), W.Get(Vars::Keys)}});
  const FString To = W.At(Vars::Chain, W.Op(TEXT("Add_IntInt"), W.Op(TEXT("Multiply_IntInt"), Move, Inputs), Buffered));
  const FString NoChain = W.If(AtLeast(W, To, TEXT("0")));
  W.Call(TEXT("FeelStart"), FString(), {{TEXT("To"), To}});
  W.Open.Append(Ended);
  W.Open.Append({Skip, NoCancel, NoChain});

  // From idle, a buffered input starts its move.
  Skip = W.If(All(W, {W.Op(TEXT("Less_IntInt"), Move, TEXT("0")), AtLeast(W, Buffered, TEXT("0"))}));
  const FString Starts = W.At(Vars::Starts, Buffered);
  const FString NoStart = W.If(AtLeast(W, Starts, TEXT("0")));
  W.Call(TEXT("FeelStart"), FString(), {{TEXT("To"), Starts}});
  W.Open.Append({Skip, NoStart});

  // An active frame strikes.
  Skip = W.If(AtLeast(W, Move, TEXT("0")));
  const FString Startup = W.At(Vars::Startup, Move);
  const FString Inactive = W.If(All(W, {AtLeast(W, Frame, Startup), W.Op(TEXT("Less_IntInt"), Frame, W.Op(TEXT("Add_IntInt"), Startup, W.At(Vars::Active, Move)))}));
  W.Call(TEXT("FeelStrike"), FString(), {});
  W.Open.Append({Skip, Inactive});

  // The buffer ages; the trauma decays.
  Skip = W.If(AtLeast(W, Buffered, TEXT("0")));
  W.Add(Vars::BufferAge, TEXT("1"));
  const FString Fresh = W.If(W.Op(TEXT("Greater_IntInt"), W.Get(Vars::BufferAge), W.Get(Vars::Buffer)));
  W.Set(Vars::Buffered, TEXT("-1"));
  W.Open.Append({Skip, Fresh});
  W.Set(Vars::Trauma, Decay(W));
  return W.S;
}
} // namespace McpFeel
