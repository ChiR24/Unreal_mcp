// Copyright (c) 2025 EngineWire Contributors
// The juice bundle as a behaviour recipe (McpBlueprintBehaviour::Author), with plain engine nodes only:
//   PlayJuice(Event, Magnitude, Location): the event's layers at once, each value kept in its receipt variable first
//     (a random pitch is then the same one played and kept): the burst (SpawnSystemAtLocation, pooled, its scale by
//     the area law, User.Magnitude set for a system that reads it; an authored burst's User.JuiceCount, the look's
//     count times the scale squared, User.JuiceSize and User.JuiceSpeed, its sprite and throw times the scale), the shake (StartCameraShake on the first player's
//     camera, trauma squared), the hit pause (the world slowed once, JuiceRestore timed for the longer of the pause
//     asked and the one still running, in game time) and the sound (SpawnSoundAtLocation, its amplitude by the sone
//     law, its pitch dropped with magnitude and jittered).
//   JuiceRestore: the dilation saved when the pause began is put back.
//   Juice_<Name>(Magnitude, Location): PlayJuice with the event's index.
#include "Domains/BlueprintGraph/Behaviour/McpBPRecipeWriter.h"
#include "Domains/Effect/Juice/McpJuice.h"

namespace McpJuice {
namespace {
const FString Category = TEXT("Game Juice");
const TCHAR *const NiagaraLib = TEXT("/Script/Niagara.NiagaraFunctionLibrary");
const TCHAR *const Restore = TEXT("JuiceRestore");

template <typename T> TArray<T> Column(const FSpec &Spec, TFunctionRef<T(const FEvent &)> Of) {
  TArray<T> Out;
  for (const FEvent &E : Spec.Events) {
    Out.Add(Of(E));
  }
  return Out;
}

TSharedPtr<FJsonValue> Assets(const TCHAR *Name, const TCHAR *Class, const TArray<FString> &Paths) {
  return McpRecipeSteps::List<FString>(Name, FString(TEXT("Object:")) + Class, Paths, Category,
                       [](const FString &P) -> TSharedPtr<FJsonValue> { return MakeShared<FJsonValueString>(P.IsEmpty() ? TEXT("None") : *P); });
}

TArray<TSharedPtr<FJsonValue>> Variables(const FSpec &Spec) {
  using namespace McpRecipeSteps;
  auto Real = [&Spec](TFunctionRef<double(const FEvent &)> Of) { return Column<double>(Spec, Of); };
  TArray<TSharedPtr<FJsonValue>> Out = {
      Strings(Vars::Names, Column<FString>(Spec, [](const FEvent &E) { return E.Name; }), Category),
      Assets(Vars::Burst, TEXT("/Script/Niagara.NiagaraSystem"), Column<FString>(Spec, [](const FEvent &E) { return E.Burst; })),
      Assets(Vars::Sound, TEXT("/Script/Engine.SoundBase"), Column<FString>(Spec, [](const FEvent &E) { return E.Sound; })),
      Reals(Vars::BurstSize, Real([](const FEvent &E) { return E.BurstSize; }), Category),
      Reals(Vars::BurstCount, Real([](const FEvent &E) { return E.bAuthorBurst ? double(E.Look.Particles) : 0.0; }), Category),
      Reals(Vars::BurstSprite, Real([](const FEvent &E) { return E.bAuthorBurst ? E.Look.Size : 0.0; }), Category),
      Reals(Vars::BurstSpeed, Real([](const FEvent &E) { return E.bAuthorBurst ? E.Look.Speed : 0.0; }), Category), Reals(Vars::Shake, Real([](const FEvent &E) { return E.Shake; }), Category),
      Reals(Vars::Hitstop, Real([](const FEvent &E) { return E.HitstopMs / 1000.0; }), Category),
      Reals(Vars::Loudness, Real([](const FEvent &E) { return E.Loudness; }), Category),
      Reals(Vars::PitchDrop, Real([](const FEvent &E) { return E.PitchDrop; }), Category),
      Reals(Vars::PitchJitter, Real([](const FEvent &E) { return E.PitchJitter; }), Category),
      Variable(Vars::Dilation, TEXT("Double"), Num(Spec.Dilation), true, Category),
      Variable(Vars::ShakeClass, TEXT("Class:/Script/Engine.CameraShakeBase"), Spec.ShakeClass, true, Category),
      Variable(Vars::Saved, TEXT("Double"), TEXT("1.0"), false, Category), Variable(Vars::Paused, TEXT("Bool"), FString(), false, Category),
      Variable(Vars::LastBurst, TEXT("Object:/Script/Niagara.NiagaraComponent"), FString(), false, Category),
      Variable(Vars::LastSound, TEXT("Object:/Script/Engine.AudioComponent"), FString(), false, Category)};
  for (const TCHAR *Name : {Vars::LastBurstScale, Vars::LastShakeScale, Vars::LastVolume, Vars::LastPitch, Vars::LastHitstop}) {
    Out.Add(Variable(Name, TEXT("Double"), FString(), false, Category));
  }
  return Out;
}

// Variable = None.
void Clear(McpRecipeSteps::FWriter &W, const TCHAR *Variable) {
  const FString I = W.Id();
  W.Do(W.S.Node(I, TEXT("VariableSet"), Variable), I, {});
}

FString Pow(McpRecipeSteps::FWriter &W, const FString &Base, const FString &Exp) { return W.Pure(TEXT("MultiplyMultiply_FloatFloat"), McpRecipeSteps::MathLib, {{TEXT("Base"), Base}, {TEXT("Exp"), Exp}}); }
FString Mul(McpRecipeSteps::FWriter &W, const FString &A, const FString &B) { return W.Op(TEXT("Multiply_DoubleDouble"), A, B); }
FString And(McpRecipeSteps::FWriter &W, const FString &A, const FString &B) { return W.Op(TEXT("BooleanAND"), A, B); }
FString Valid(McpRecipeSteps::FWriter &W, const FString &Object) { return W.Pure(TEXT("IsValid"), McpRecipeSteps::SystemLib, {{TEXT("Object"), Object}}); }

McpRecipeSteps::FSteps PlaySteps() {
  using namespace McpRecipeSteps;
  FWriter W(TEXT("pj"), TEXT("$fpj.then"));
  const FString Event = TEXT("$fpj.Event"), Location = TEXT("$fpj.Location");
  const FString M = W.Pure(TEXT("FClamp"), MathLib, {{TEXT("Value"), TEXT("$fpj.Magnitude")}, {TEXT("Min"), TEXT("0.0")}, {TEXT("Max"), TEXT("1.0")}});
  const FString Positive = TEXT("0.0");

  // The burst.
  W.Set(Vars::LastBurstScale, Mul(W, W.At(Vars::BurstSize, Event), Pow(W, M, Num(1.0 / (2.0 * AreaExponent)))));
  Clear(W, Vars::LastBurst);
  const FString System = W.At(Vars::Burst, Event);
  const FString NoBurst = W.If(And(W, Valid(W, System), W.Op(TEXT("Greater_DoubleDouble"), W.Get(Vars::LastBurstScale), Positive)));
  const FString Spawned = W.Call(TEXT("SpawnSystemAtLocation"), NiagaraLib,
                                 {{TEXT("SystemTemplate"), System}, {TEXT("Location"), Location},
                                  {TEXT("Scale"), W.Pure(TEXT("Conv_DoubleToVector"), MathLib, {{TEXT("InDouble"), W.Get(Vars::LastBurstScale)}})},
                                  {TEXT("PoolingMethod"), TEXT("AutoRelease")}});
  W.Set(Vars::LastBurst, FWriter::PinOf(Spawned, TEXT("ReturnValue")));
  W.Call(TEXT("SetVariableFloat"), TEXT("/Script/Niagara.NiagaraComponent"),
         {{TEXT("self"), W.Get(Vars::LastBurst)}, {TEXT("InVariableName"), TEXT("Magnitude")}, {TEXT("InValue"), M}});
  // An authored burst: its count grows as the scale squared (the density holds as it grows), its sprites and its throw as
  // the scale (a system's scale moves its particles' spawn but not their velocity, so the throw is set, not inherited).
  const FString Scale = W.Get(Vars::LastBurstScale);
  const FString NotAuthored = W.If(W.Op(TEXT("Greater_DoubleDouble"), W.At(Vars::BurstCount, Event), Positive));
  const FString Count = W.Pure(TEXT("Round"), MathLib, {{TEXT("A"), Mul(W, W.At(Vars::BurstCount, Event), Mul(W, Scale, Scale))}});
  W.Call(TEXT("SetVariableInt"), TEXT("/Script/Niagara.NiagaraComponent"),
         {{TEXT("self"), W.Get(Vars::LastBurst)}, {TEXT("InVariableName"), TEXT("JuiceCount")}, {TEXT("InValue"), W.Op(TEXT("Max"), Count, TEXT("1"))}});
  W.Call(TEXT("SetVariableFloat"), TEXT("/Script/Niagara.NiagaraComponent"),
         {{TEXT("self"), W.Get(Vars::LastBurst)}, {TEXT("InVariableName"), TEXT("JuiceSize")}, {TEXT("InValue"), Mul(W, W.At(Vars::BurstSprite, Event), Scale)}});
  W.Call(TEXT("SetVariableFloat"), TEXT("/Script/Niagara.NiagaraComponent"),
         {{TEXT("self"), W.Get(Vars::LastBurst)}, {TEXT("InVariableName"), TEXT("JuiceSpeed")}, {TEXT("InValue"), Mul(W, W.At(Vars::BurstSpeed, Event), Scale)}});
  W.Open.Add(NotAuthored);
  W.Open.Add(NoBurst);

  // The shake.
  W.Set(Vars::LastShakeScale, Mul(W, W.At(Vars::Shake, Event), Mul(W, M, M)));
  const FString NoShake = W.If(And(W, W.Pure(TEXT("IsValidClass"), SystemLib, {{TEXT("Class"), W.Get(Vars::ShakeClass)}}),
                                   W.Op(TEXT("Greater_DoubleDouble"), W.Get(Vars::LastShakeScale), Positive)));
  const FString Camera = W.Pure(TEXT("GetPlayerCameraManager"), StaticsLib, {{TEXT("PlayerIndex"), TEXT("0")}});
  const FString NoCamera = W.If(Valid(W, Camera));
  W.Call(TEXT("StartCameraShake"), TEXT("/Script/Engine.PlayerCameraManager"),
         {{TEXT("self"), Camera}, {TEXT("ShakeClass"), W.Get(Vars::ShakeClass)}, {TEXT("Scale"), W.Get(Vars::LastShakeScale)}});
  W.Open.Append({NoShake, NoCamera});

  // The hit pause: the world slowed once; the dilation it had is kept to put back.
  W.Set(Vars::LastHitstop, Mul(W, W.At(Vars::Hitstop, Event), M));
  const FString NoPause = W.If(W.Op(TEXT("GreaterEqual_DoubleDouble"), W.Get(Vars::LastHitstop), Num(FrameSeconds)));
  const FString Running = W.If(W.Pure(TEXT("Not_PreBool"), MathLib, {{TEXT("A"), W.Get(Vars::Paused)}}));
  W.Set(Vars::Saved, W.Pure(TEXT("GetGlobalTimeDilation"), StaticsLib, {}));
  W.Set(Vars::Paused, TEXT("true"));
  W.Open.Add(Running);
  W.Call(TEXT("SetGlobalTimeDilation"), StaticsLib, {{TEXT("TimeDilation"), W.Get(Vars::Dilation)}});
  // Timers run in game time, which the pause slows: the pause's real seconds times the dilation.
  const FString Left = W.Pure(TEXT("K2_GetTimerRemainingTime"), SystemLib, {{TEXT("Object"), W.Self()}, {TEXT("FunctionName"), Restore}});
  W.Call(TEXT("K2_SetTimer"), SystemLib,
         {{TEXT("Object"), W.Self()}, {TEXT("FunctionName"), Restore}, {TEXT("Time"), W.Op(TEXT("FMax"), Mul(W, W.Get(Vars::LastHitstop), W.Get(Vars::Dilation)), Left)},
          {TEXT("bLooping"), TEXT("false")}});
  W.Open.Add(NoPause);

  // The sound.
  const FString Semitones = W.Op(TEXT("Add_DoubleDouble"), Mul(W, W.Op(TEXT("Subtract_DoubleDouble"), TEXT("0.0"), W.At(Vars::PitchDrop, Event)), M),
                                 W.Pure(TEXT("RandomFloatInRange"), MathLib,
                                        {{TEXT("Min"), W.Op(TEXT("Subtract_DoubleDouble"), TEXT("0.0"), W.At(Vars::PitchJitter, Event))},
                                         {TEXT("Max"), W.At(Vars::PitchJitter, Event)}}));
  W.Set(Vars::LastPitch, Pow(W, TEXT("2.0"), W.Op(TEXT("Divide_DoubleDouble"), Semitones, TEXT("12.0"))));
  W.Set(Vars::LastVolume, Mul(W, Pow(W, TEXT("10.0"), W.Op(TEXT("Divide_DoubleDouble"), W.At(Vars::Loudness, Event), TEXT("20.0"))),
                              Pow(W, M, Num(1.0 / LoudnessExponent))));
  Clear(W, Vars::LastSound);
  const FString Sound = W.At(Vars::Sound, Event);
  const FString NoSound = W.If(And(W, Valid(W, Sound), W.Op(TEXT("Greater_DoubleDouble"), W.Get(Vars::LastVolume), Positive)));
  const FString Played = W.Call(TEXT("SpawnSoundAtLocation"), StaticsLib,
                                {{TEXT("Sound"), Sound}, {TEXT("Location"), Location}, {TEXT("VolumeMultiplier"), W.Get(Vars::LastVolume)},
                                 {TEXT("PitchMultiplier"), W.Get(Vars::LastPitch)}});
  W.Set(Vars::LastSound, FWriter::PinOf(Played, TEXT("ReturnValue")));
  W.Open.Add(NoSound);
  return W.S;
}

McpRecipeSteps::FSteps RestoreSteps() {
  using namespace McpRecipeSteps;
  FWriter W(TEXT("jr"), TEXT("$fjr.then"));
  W.If(W.Get(Vars::Paused));
  W.Call(TEXT("SetGlobalTimeDilation"), StaticsLib, {{TEXT("TimeDilation"), W.Get(Vars::Saved)}});
  W.Set(Vars::Paused, TEXT("false"));
  W.Call(TEXT("K2_ClearTimer"), SystemLib, {{TEXT("Object"), W.Self()}, {TEXT("FunctionName"), Restore}});
  return W.S;
}

McpRecipeSteps::FSteps EventSteps(const FString &Id, int32 Index) {
  using namespace McpRecipeSteps;
  FWriter W(Id + TEXT("s"), FWriter::PinOf(Id, TEXT("then")));
  W.Call(TEXT("PlayJuice"), FString(),
         {{TEXT("Event"), FString::FromInt(Index)}, {TEXT("Magnitude"), FWriter::PinOf(Id, TEXT("Magnitude"))}, {TEXT("Location"), FWriter::PinOf(Id, TEXT("Location"))}});
  return W.S;
}
} // namespace

TSharedPtr<FJsonObject> Recipe(const FSpec &Spec) {
  using namespace McpRecipeSteps;
  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
  Out->SetStringField(TEXT("description"), TEXT("Game juice: feedback bundles (burst, camera shake, hit pause, sound) scaled by magnitude."));
  Out->SetStringField(TEXT("tag"), Tag);
  Out->SetArrayField(TEXT("variables"), Variables(Spec));
  const TArray<TSharedPtr<FJsonValue>> Args = {Pin(TEXT("Magnitude"), TEXT("Double")), Pin(TEXT("Location"), TEXT("Vector"))};
  TArray<TSharedPtr<FJsonValue>> Functions = {
      Function(TEXT("fpj"), TEXT("PlayJuice"), {Pin(TEXT("Event"), TEXT("Int")), Pin(TEXT("Magnitude"), TEXT("Double")), Pin(TEXT("Location"), TEXT("Vector"))}, {}, false,
               PlaySteps()),
      Function(TEXT("fjr"), Restore, {}, {}, false, RestoreSteps())};
  for (int32 I = 0; I < Spec.Events.Num(); ++I) {
    const FString Id = FString::Printf(TEXT("fje%d"), I);
    Functions.Add(Function(Id, FunctionOf(Spec.Events[I]), Args, {}, false, EventSteps(Id, I)));
  }
  for (const TSharedPtr<FJsonValue> &Fn : Functions) {
    Fn->AsObject()->SetBoolField(TEXT("isPublic"), true);
  }
  Out->SetArrayField(TEXT("functions"), Functions);
  return Out;
}
} // namespace McpJuice
