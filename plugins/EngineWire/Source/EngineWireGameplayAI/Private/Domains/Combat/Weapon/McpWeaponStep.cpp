// Copyright (c) 2025 EngineWire Contributors
// WeaponStep(Fire, Reload): McpWeapon::Step in plain nodes, one 60 Hz frame of the gun; WeaponFire, the shot's state.
//   The press is the trigger newly down. A reload counts down (the magazine refilled at its end); else a reload key
//   with rounds missing starts one; else the mode's want (held, pressed, or a burst under way) fires when the
//   cooldown has run out and a round is left. The cooldown keeps its fraction while the trigger keeps the gun busy.
//   Once the recover delay has passed, the recoil settles toward zero and the spread toward its base.
// The event graph: the timer, the keys, and the view turned by each frame's change in recoil.
#include "Domains/Combat/Weapon/McpWeaponGraphs.h"
#include "Domains/Combat/Weapon/McpWeaponVars.h"

namespace McpWeapon {
namespace {
FString All(McpRecipeSteps::FWriter &W, std::initializer_list<FString> Conditions) {
  FString Out;
  for (const FString &C : Conditions) {
    Out = Out.IsEmpty() ? C : W.Op(TEXT("BooleanAND"), Out, C);
  }
  return Out;
}
FString Any(McpRecipeSteps::FWriter &W, std::initializer_list<FString> Conditions) {
  FString Out;
  for (const FString &C : Conditions) {
    Out = Out.IsEmpty() ? C : W.Op(TEXT("BooleanOR"), Out, C);
  }
  return Out;
}
void AddReal(McpRecipeSteps::FWriter &W, const TCHAR *Variable, const FString &Delta) { W.Set(Variable, W.Op(TEXT("Add_DoubleDouble"), W.Get(Variable), Delta)); }
} // namespace

McpRecipeSteps::FSteps StepFunction() {
  using namespace McpRecipeSteps;
  FWriter W(TEXT("ws"), TEXT("$fws.then"));
  const FString Fire = TEXT("$fws.Fire"), ReloadKey = TEXT("$fws.Reload");
  W.Set(Vars::Press, W.Op(TEXT("BooleanAND"), Fire, W.Pure(TEXT("Not_PreBool"), MathLib, {{TEXT("A"), W.Get(Vars::Held)}})));
  W.Set(Vars::Held, Fire);
  W.Set(Vars::Fired, TEXT("false"));
  W.Set(Vars::Since, W.Pure(TEXT("Min"), MathLib, {{TEXT("A"), W.Op(TEXT("Add_IntInt"), W.Get(Vars::Since), TEXT("1"))}, {TEXT("B"), TEXT("100000")}}));
  FString Skip = W.If(W.Op(TEXT("Greater_DoubleDouble"), W.Get(Vars::Cooldown), TEXT("0.0")));
  AddReal(W, Vars::Cooldown, TEXT("-1.0"));
  W.Open.Add(Skip);

  // A reload counts down.
  const FString NotReloading = W.If(W.Op(TEXT("Greater_IntInt"), W.Get(Vars::Reload), TEXT("0")));
  W.Set(Vars::Reload, W.Op(TEXT("Subtract_IntInt"), W.Get(Vars::Reload), TEXT("1")));
  Skip = W.If(W.Op(TEXT("EqualEqual_IntInt"), W.Get(Vars::Reload), TEXT("0")));
  W.Set(Vars::Ammo, W.Get(Vars::Magazine));
  W.Set(Vars::Shot, TEXT("0"));
  W.Open.Add(Skip);
  const TArray<FString> Counted = W.Open;

  // The reload key, with rounds missing.
  W.Open = {NotReloading};
  const FString NoReload = W.If(All(W, {ReloadKey, W.Op(TEXT("Less_IntInt"), W.Get(Vars::Ammo), W.Get(Vars::Magazine))}));
  W.Set(Vars::Reload, W.Get(Vars::ReloadFrames));
  W.Set(Vars::BurstLeft, TEXT("0"));
  const TArray<FString> Started = W.Open;

  // The mode's want, when the gun is ready.
  W.Open = {NoReload};
  const FString Mode = W.Get(Vars::Mode);
  auto ModeIs = [&](const TCHAR *M) { return W.Op(TEXT("EqualEqual_IntInt"), Mode, M); };
  Skip = W.If(All(W, {ModeIs(TEXT("2")), W.Get(Vars::Press), W.Op(TEXT("EqualEqual_IntInt"), W.Get(Vars::BurstLeft), TEXT("0"))}));
  W.Set(Vars::BurstLeft, W.Get(Vars::Burst));
  W.Open.Add(Skip);
  const FString Want = Any(W, {All(W, {ModeIs(TEXT("0")), Fire}), All(W, {ModeIs(TEXT("1")), W.Get(Vars::Press)}),
                              All(W, {ModeIs(TEXT("2")), W.Op(TEXT("Greater_IntInt"), W.Get(Vars::BurstLeft), TEXT("0"))})});
  Skip = W.If(All(W, {Want, W.Op(TEXT("LessEqual_DoubleDouble"), W.Get(Vars::Cooldown), TEXT("0.0")), W.Op(TEXT("Greater_IntInt"), W.Get(Vars::Ammo), TEXT("0"))}));
  W.Call(TEXT("WeaponFire"), FString(), {});
  W.Open.Add(Skip);
  W.Open.Append(Counted);
  W.Open.Append(Started);

  // An idle gun keeps no debt of cooldown.
  Skip = W.If(All(W, {W.Pure(TEXT("Not_PreBool"), MathLib, {{TEXT("A"), W.Get(Vars::Fired)}}), W.Op(TEXT("Less_DoubleDouble"), W.Get(Vars::Cooldown), TEXT("0.0"))}));
  W.Set(Vars::Cooldown, TEXT("0.0"));
  W.Open.Add(Skip);

  // Settling.
  Skip = W.If(W.Op(TEXT("Greater_IntInt"), W.Get(Vars::Since), W.Get(Vars::RecoverDelay)));
  const FString Settle = W.Op(TEXT("Multiply_DoubleDouble"), W.Get(Vars::Recover), Num(StepSeconds));
  const FString Negative = W.Op(TEXT("Multiply_DoubleDouble"), Settle, TEXT("-1.0"));
  for (const TCHAR *Axis : {Vars::RecoilPitch, Vars::RecoilYaw}) {
    const FString Value = W.Get(Axis);
    W.Set(Axis, W.Op(TEXT("Subtract_DoubleDouble"), Value, W.Pure(TEXT("FClamp"), MathLib, {{TEXT("Value"), Value}, {TEXT("Min"), Negative}, {TEXT("Max"), Settle}})));
  }
  const FString Closed = W.Op(TEXT("Subtract_DoubleDouble"), W.Get(Vars::Spread), W.Op(TEXT("Multiply_DoubleDouble"), W.Get(Vars::SpreadDecay), Num(StepSeconds)));
  W.Set(Vars::Spread, W.Op(TEXT("FMax"), W.Get(Vars::SpreadBase), Closed));
  W.Open.Add(Skip);
  return W.S;
}

McpRecipeSteps::FSteps FireFunction() {
  using namespace McpRecipeSteps;
  FWriter W(TEXT("wf"), TEXT("$fwf.then"));
  W.Set(Vars::Fired, TEXT("true"));
  W.Set(Vars::Ammo, W.Op(TEXT("Subtract_IntInt"), W.Get(Vars::Ammo), TEXT("1")));
  AddReal(W, Vars::Cooldown, W.Op(TEXT("Divide_DoubleDouble"), TEXT("3600.0"), W.Get(Vars::Rpm)));
  W.Set(Vars::Shots, W.Op(TEXT("Add_IntInt"), W.Get(Vars::Shots), TEXT("1")));
  const FString Length = W.Pure(TEXT("Array_Length"), ArrayLib, {{TEXT("TargetArray"), W.Get(Vars::KickPitch)}});
  const FString Kick = W.Op(TEXT("Percent_IntInt"), W.Get(Vars::Shot), W.Pure(TEXT("Max"), MathLib, {{TEXT("A"), Length}, {TEXT("B"), TEXT("1")}}));
  for (const TPair<const TCHAR *, const TCHAR *> &Axis : {TPair<const TCHAR *, const TCHAR *>(Vars::KickPitch, Vars::RecoilPitch), TPair<const TCHAR *, const TCHAR *>(Vars::KickYaw, Vars::RecoilYaw)}) {
    const FString Skip = W.If(W.Pure(TEXT("Array_IsValidIndex"), ArrayLib, {{TEXT("TargetArray"), W.Get(Axis.Key)}, {TEXT("IndexToTest"), Kick}}));
    AddReal(W, Axis.Value, W.At(Axis.Key, Kick));
    W.Open.Add(Skip);
  }
  W.Set(Vars::Spread, W.Op(TEXT("FMin"), W.Get(Vars::SpreadMax), W.Op(TEXT("Add_DoubleDouble"), W.Get(Vars::Spread), W.Get(Vars::SpreadPerShot))));
  W.Set(Vars::Shot, W.Op(TEXT("Add_IntInt"), W.Get(Vars::Shot), TEXT("1")));
  W.Set(Vars::Since, TEXT("0"));
  FString Skip = W.If(W.Op(TEXT("EqualEqual_IntInt"), W.Get(Vars::Mode), TEXT("2")));
  W.Set(Vars::BurstLeft, W.Op(TEXT("Subtract_IntInt"), W.Get(Vars::BurstLeft), TEXT("1")));
  W.Open.Add(Skip);
  Skip = W.If(W.Op(TEXT("EqualEqual_IntInt"), W.Get(Vars::Ammo), TEXT("0")));
  W.Set(Vars::Reload, W.Get(Vars::ReloadFrames));
  W.Set(Vars::BurstLeft, TEXT("0"));
  W.Open.Add(Skip);
  Skip = W.If(W.Pure(TEXT("Not_PreBool"), MathLib, {{TEXT("A"), W.Get(Vars::Dry)}}));
  W.Call(TEXT("WeaponShoot"), FString(), {});
  W.Open.Add(Skip);
  return W.S;
}

TArray<TSharedPtr<FJsonValue>> EventGraph() {
  using namespace McpRecipeSteps;
  FWriter W(TEXT("wg"), TEXT("$wbBegin.then"));
  const FString Timer = W.Call(TEXT("K2_SetTimerDelegate"), SystemLib, {{TEXT("Time"), Num(StepSeconds)}, {TEXT("bLooping"), TEXT("true")}});
  const TSharedPtr<FJsonObject> Tick = W.S.Node(TEXT("wgTick"), TEXT("CreateDelegate"), TEXT("K2_SetTimerDelegate"), SystemLib);
  Tick->SetStringField(TEXT("pinName"), TEXT("Delegate"));
  Tick->SetStringField(TEXT("eventName"), TEXT("WeaponTick"));
  W.S.Link(TEXT("$wgTick.OutputDelegate"), FWriter::PinOf(Timer, TEXT("Delegate")));

  W.Open = {TEXT("$wgTick_event.then")};
  W.Call(TEXT("WeaponStep"), FString(), {{TEXT("Fire"), W.Op(TEXT("BooleanOR"), W.Get(Vars::FireDown), W.Get(Vars::Tapped))}, {TEXT("Reload"), W.Get(Vars::ReloadPending)}});
  W.Set(Vars::Tapped, TEXT("false"));
  W.Set(Vars::ReloadPending, TEXT("false"));
  // The view turns by this frame's change in recoil.
  const FString Controller = W.Pure(TEXT("GetController"), TEXT("/Script/Engine.Pawn"), {});
  const FString Skip = W.If(W.Pure(TEXT("IsValid"), SystemLib, {{TEXT("Object"), Controller}}));
  const FString Now = W.Pure(TEXT("GetControlRotation"), TEXT("/Script/Engine.Controller"), {{TEXT("self"), Controller}});
  auto Part = [&](const TCHAR *Axis) { return W.Pure(TEXT("BreakRotator"), MathLib, {{TEXT("InRot"), Now}}, Axis); };
  auto Turned = [&](const TCHAR *Axis, const TCHAR *Recoil, const TCHAR *Applied) {
    return W.Op(TEXT("Add_DoubleDouble"), Part(Axis), W.Op(TEXT("Subtract_DoubleDouble"), W.Get(Recoil), W.Get(Applied)));
  };
  const FString To = W.Pure(TEXT("MakeRotator"), MathLib, {{TEXT("Roll"), Part(TEXT("Roll"))}, {TEXT("Pitch"), Turned(TEXT("Pitch"), Vars::RecoilPitch, Vars::AppliedPitch)},
                                                            {TEXT("Yaw"), Turned(TEXT("Yaw"), Vars::RecoilYaw, Vars::AppliedYaw)}});
  W.Call(TEXT("SetControlRotation"), TEXT("/Script/Engine.Controller"), {{TEXT("self"), Controller}, {TEXT("NewRotation"), To}});
  W.Open.Add(Skip);
  W.Set(Vars::AppliedPitch, W.Get(Vars::RecoilPitch));
  W.Set(Vars::AppliedYaw, W.Get(Vars::RecoilYaw));
  return W.S.Out;
}
} // namespace McpWeapon
