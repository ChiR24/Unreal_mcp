// Copyright (c) 2025 EngineWire Contributors
// Suppressive fire on the soldier: while its order is to suppress, the tree keeps its controller's focus on the threat
// (so its aim, the control rotation, tracks it) and TacticsFireAt holds the trigger in bursts from the moment the order
// came (McpTactics::FireStep is the model). An armed soldier's trigger is the weapon's own (compile_weapon_handling's
// WeaponFireDown, read by its step each frame), so the rounds, their rate, spread, magazine and reload are the weapon's.
// TacticsFireAt's node ids start with pz and its entry is "$pzf".
#include "Domains/AI/Tactics/McpTacticsPlanGraphs.h"
#include "Domains/Combat/Weapon/McpWeapon.h"

namespace McpTactics::PlanGraph {
FSteps FireAtFunction(bool bArmed) {
  FWriter W(TEXT("pz"), TEXT("$pzf.then"));
  const FString Now = TEXT("$pzf.Now");
  // The soldier's own order, off when no AI runs it.
  W.Set(Vars::Suppressing, TEXT("false"));
  const FString Of = Board(W, W.Self());
  const FString Unrun = W.If(IsValid(W, Of));
  W.Set(Vars::Suppressing, IntIs(W, W.Pure(TEXT("GetValueAsInt"), BoardClass, {{TEXT("self"), Of}, {TEXT("KeyName"), OrderKey}}), FString::FromInt(int32(EOrder::Suppress))));
  W.Open.Add(Unrun);
  const FString Kept = W.If(And(W, W.Get(Vars::Suppressing), Not(W, W.Get(Vars::WasSuppressing))));
  W.Set(Vars::FireSince, Now);
  W.Open.Add(Kept);
  W.Set(Vars::WasSuppressing, W.Get(Vars::Suppressing));
  const FString Into = W.Pure(TEXT("Percent_FloatFloat"), MathLib,
                              {{TEXT("A"), W.Op(TEXT("Subtract_DoubleDouble"), Now, W.Get(Vars::FireSince))},
                               {TEXT("B"), W.Op(TEXT("Add_DoubleDouble"), W.Get(Vars::Burst), W.Get(Vars::Pause))}});
  W.Set(Vars::Firing, And(W, W.Get(Vars::Suppressing), W.Op(TEXT("Less_DoubleDouble"), Into, W.Get(Vars::Burst))));
  if (bArmed) {
    W.Set(WeaponTrigger, W.Get(Vars::Firing));
  }
  return W.S;
}

void FireTimer(FWriter &W) {
  const FString Timer = W.Call(TEXT("K2_SetTimerDelegate"), SystemLib, {{TEXT("Time"), McpRecipeSteps::Num(McpWeapon::StepSeconds)}, {TEXT("bLooping"), TEXT("true")}});
  const TSharedPtr<FJsonObject> Tick = W.S.Node(TEXT("pzTick"), TEXT("CreateDelegate"), TEXT("K2_SetTimerDelegate"), SystemLib);
  Tick->SetStringField(TEXT("pinName"), TEXT("Delegate"));
  Tick->SetStringField(TEXT("eventName"), TEXT("TacticsFireTick"));
  W.S.Link(TEXT("$pzTick.OutputDelegate"), FWriter::PinOf(Timer, TEXT("Delegate")));
  const TArray<FString> Begun = W.Open;
  W.Open = {TEXT("$pzTick_event.then")};
  W.Call(FireAt, FString(), {{TEXT("Now"), W.Pure(TEXT("GetTimeSeconds"), StaticsLib, {})}});
  W.Open = Begun;
}
} // namespace McpTactics::PlanGraph
