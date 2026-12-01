// Copyright (c) 2025 EngineWire Contributors
// The combat feel's event graph and its inputs.
//   BeginPlay -> Set Timer by Event (1/60 s, looping) on a matching event CombatTick.
//   CombatTick: CombatStep with the pending input, which is then cleared; with a camera, the shake: trauma squared times
//   FeelShakeAngle, on pitch, yaw and roll each from its own stretch of Perlin noise, turned onto the camera as the
//   change since the last tick (so the camera's own rotation is left as it was).
//   Each input: its key's press (Enhanced Input, Started) makes it the pending input.
#include "Domains/Combat/Feel/McpFeel.h"
#include "Domains/Combat/Feel/McpFeelVars.h"
#include "Domains/Combat/Feel/McpFeelWriter.h"

namespace McpFeel {
TArray<TSharedPtr<FJsonValue>> EventGraph(const FString &Camera) {
  using namespace McpRecipeSteps;
  FWriter W(TEXT("fg"), TEXT("$fbBegin.then"));
  const FString Timer = W.Call(TEXT("K2_SetTimerDelegate"), SystemLib, {{TEXT("Time"), FString::Printf(TEXT("%.17g"), StepSeconds)}, {TEXT("bLooping"), TEXT("true")}});
  const TSharedPtr<FJsonObject> Tick = W.S.Node(TEXT("fgTick"), TEXT("CreateDelegate"), TEXT("K2_SetTimerDelegate"), SystemLib);
  Tick->SetStringField(TEXT("pinName"), TEXT("Delegate"));
  Tick->SetStringField(TEXT("eventName"), TEXT("CombatTick"));
  W.S.Link(TEXT("$fgTick.OutputDelegate"), FWriter::PinOf(Timer, TEXT("Delegate")));

  W.Open = {TEXT("$fgTick_event.then")};
  W.Call(TEXT("CombatStep"), FString(), {{TEXT("Input"), W.Get(Vars::Pending)}});
  W.Set(Vars::Pending, TEXT("-1"));
  if (Camera.IsEmpty()) {
    return W.S.Out;
  }
  const FString Amount = W.Op(TEXT("Multiply_DoubleDouble"), W.Op(TEXT("Multiply_DoubleDouble"), W.Get(Vars::Trauma), W.Get(Vars::Trauma)), W.Get(Vars::ShakeAngle));
  const FString Time = W.Op(TEXT("Multiply_DoubleDouble"), W.Pure(TEXT("GetTimeSeconds"), StaticsLib, {}), TEXT("25.0"));
  auto Axis = [&](const TCHAR *Seed) {
    const FString Noise = W.Pure(TEXT("PerlinNoise1D"), MathLib, {{TEXT("Value"), W.Op(TEXT("Add_DoubleDouble"), Time, Seed)}});
    return W.Op(TEXT("Multiply_DoubleDouble"), Amount, Noise);
  };
  const FString Pitch = Axis(TEXT("0.0")), Yaw = Axis(TEXT("100.0")), Roll = Axis(TEXT("200.0"));
  const FString Turn = W.Pure(TEXT("MakeRotator"), MathLib,
                              {{TEXT("Roll"), W.Op(TEXT("Subtract_DoubleDouble"), Roll, W.Get(Vars::ShakeRoll))},
                               {TEXT("Pitch"), W.Op(TEXT("Subtract_DoubleDouble"), Pitch, W.Get(Vars::ShakePitch))},
                               {TEXT("Yaw"), W.Op(TEXT("Subtract_DoubleDouble"), Yaw, W.Get(Vars::ShakeYaw))}});
  W.Call(TEXT("K2_AddRelativeRotation"), TEXT("/Script/Engine.SceneComponent"), {{TEXT("self"), W.Get(Camera)}, {TEXT("DeltaRotation"), Turn}});
  W.Set(Vars::ShakePitch, Pitch);
  W.Set(Vars::ShakeYaw, Yaw);
  W.Set(Vars::ShakeRoll, Roll);
  return W.S.Out;
}

TSharedPtr<FJsonObject> InputRecipe(int32 Input, const FString &Key) {
  using namespace McpRecipeSteps;
  const FString Id = FString::Printf(TEXT("fin%d"), Input);
  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
  Out->SetStringField(TEXT("description"), TEXT("Combat feel: a key press becomes the pending input."));
  Out->SetStringField(TEXT("tag"), FString::Printf(TEXT("CombatFeelInput%d"), Input));
  const TSharedPtr<FJsonObject> Binding = MakeShared<FJsonObject>();
  Binding->SetStringField(TEXT("id"), Id);
  Binding->SetStringField(TEXT("key"), Key);
  Out->SetObjectField(TEXT("input"), Binding);
  FWriter W(Id + TEXT("g"), FWriter::PinOf(Id, TEXT("Started")));
  W.Set(Vars::Pending, FString::FromInt(Input));
  Out->SetArrayField(TEXT("eventGraph"), W.S.Out);
  return Out;
}
} // namespace McpFeel
