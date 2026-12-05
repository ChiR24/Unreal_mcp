// Copyright (c) 2025 EngineWire Contributors
// WeaponShoot and the recipe. A shot leaves the muzzle (the Muzzle socket of the muzzle component, else the eyes)
// along the aim tilted up by the zeroing pitch, inside a cone of the current spread, and OnWeaponFired is broadcast.
// With a projectile class the round is spawned on that line (owned by the shooter) and its Projectile Movement flies
// it. Without one the flight is traced in WeaponSegments pieces over the time the round takes to cross the range (no
// longer than its Life):
// at the first blocking hit the target takes the damage for that distance, and OnWeaponHit is broadcast.
#include "Domains/Combat/Weapon/McpWeaponGraphs.h"
#include "Domains/Combat/Weapon/McpWeaponVars.h"

namespace McpWeapon {
namespace {
const FString Category = TEXT("Weapon");
const FString ActorType = TEXT("Object:/Script/Engine.Actor");

TSharedPtr<FJsonValue> Tunable(const TCHAR *Name, const TCHAR *Type, const FString &Value) { return McpRecipeSteps::Variable(Name, Type, Value, true, Category); }
TSharedPtr<FJsonValue> State(const TCHAR *Name, const TCHAR *Type, const FString &Value = FString()) { return McpRecipeSteps::Variable(Name, Type, Value, false, Category); }

TArray<TSharedPtr<FJsonValue>> Variables(const FSpec &Spec, double Zero) {
  using namespace McpRecipeSteps;
  TArray<int32> Segments;
  for (int32 I = 0; I < MaxSegments; ++I) {
    Segments.Add(I);
  }
  TArray<TSharedPtr<FJsonValue>> Out = {
      Tunable(Vars::Mode, TEXT("Int"), FString::FromInt(static_cast<int32>(Spec.Mode))), Tunable(Vars::Rpm, TEXT("Double"), Num(Spec.Rpm)),
      Tunable(Vars::Burst, TEXT("Int"), FString::FromInt(Spec.Burst)), Tunable(Vars::Magazine, TEXT("Int"), FString::FromInt(Spec.Magazine)),
      Tunable(Vars::ReloadFrames, TEXT("Int"), FString::FromInt(Spec.ReloadFrames)), Reals(Vars::KickPitch, Spec.KickPitch, Category),
      Reals(Vars::KickYaw, Spec.KickYaw, Category), Tunable(Vars::RecoverDelay, TEXT("Int"), FString::FromInt(Spec.RecoverDelay)),
      Tunable(Vars::Recover, TEXT("Double"), Num(Spec.Recover)), Tunable(Vars::SpreadBase, TEXT("Double"), Num(Spec.SpreadBase)),
      Tunable(Vars::SpreadPerShot, TEXT("Double"), Num(Spec.SpreadPerShot)), Tunable(Vars::SpreadMax, TEXT("Double"), Num(Spec.SpreadMax)),
      Tunable(Vars::SpreadDecay, TEXT("Double"), Num(Spec.SpreadDecay)), Tunable(Vars::Damage, TEXT("Double"), Num(Spec.Damage)),
      Tunable(Vars::FalloffNear, TEXT("Double"), Num(Spec.FalloffNear)), Tunable(Vars::FalloffFar, TEXT("Double"), Num(Spec.FalloffFar)),
      Tunable(Vars::FalloffMin, TEXT("Double"), Num(Spec.FalloffMin)), Tunable(Vars::Speed, TEXT("Double"), Num(Spec.Speed)),
      Tunable(Vars::GravityZ, TEXT("Double"), Num(Spec.GravityZ)), Tunable(Vars::MaxSpeed, TEXT("Double"), Num(Spec.MaxSpeed)),
      Tunable(Vars::Life, TEXT("Double"), Num(Spec.Life)), Tunable(Vars::SightHeight, TEXT("Double"), Num(Spec.SightHeight)),
      Tunable(Vars::ZeroRange, TEXT("Double"), Num(Spec.ZeroRange)), Tunable(Vars::Range, TEXT("Double"), Num(Spec.Range)),
      Tunable(Vars::Zero, TEXT("Double"), Num(Zero)), Tunable(Vars::TargetHealth, TEXT("Double"), Num(Spec.TargetHealth)),
      Tunable(Vars::Projectile, TEXT("Class:/Script/Engine.Actor"), Spec.Projectile), Tunable(Vars::FireKey, TEXT("String"), Spec.Fire),
      Tunable(Vars::ReloadKey, TEXT("String"), Spec.Reload), Ints(Vars::Segments, Segments, Category),
      State(Vars::Ammo, TEXT("Int"), FString::FromInt(Spec.Magazine)), State(Vars::Spread, TEXT("Double"), Num(Spec.SpreadBase))};
  for (const TCHAR *Name : {Vars::Reload, Vars::Shot, Vars::BurstLeft, Vars::Since, Vars::Shots}) {
    Out.Add(State(Name, TEXT("Int")));
  }
  for (const TCHAR *Name : {Vars::Cooldown, Vars::RecoilPitch, Vars::RecoilYaw, Vars::AppliedPitch, Vars::AppliedYaw}) {
    Out.Add(State(Name, TEXT("Double")));
  }
  for (const TCHAR *Name : {Vars::Held, Vars::Press, Vars::Fired, Vars::FireDown, Vars::Tapped, Vars::ReloadPending, Vars::Dry, Vars::TraceDone}) {
    Out.Add(State(Name, TEXT("Bool")));
  }
  for (const TCHAR *Name : {Vars::LastHit, Vars::Direction, Vars::Origin}) {
    Out.Add(State(Name, TEXT("Vector")));
  }
  return Out;
}

// The trace's damage at Distance, in nodes.
FString DamageAt(McpRecipeSteps::FWriter &W, const FString &Distance) {
  using namespace McpRecipeSteps;
  const FString Span = W.Op(TEXT("FMax"), TEXT("1.0"), W.Op(TEXT("Subtract_DoubleDouble"), W.Get(Vars::FalloffFar), W.Get(Vars::FalloffNear)));
  const FString Alpha = W.Pure(TEXT("FClamp"), MathLib, {{TEXT("Value"), W.Op(TEXT("Divide_DoubleDouble"), W.Op(TEXT("Subtract_DoubleDouble"), Distance, W.Get(Vars::FalloffNear)), Span)},
                                                       {TEXT("Min"), TEXT("0.0")}, {TEXT("Max"), TEXT("1.0")}});
  return W.Op(TEXT("Multiply_DoubleDouble"), W.Get(Vars::Damage), W.Pure(TEXT("Lerp"), MathLib, {{TEXT("A"), TEXT("1.0")}, {TEXT("B"), W.Get(Vars::FalloffMin)}, {TEXT("Alpha"), Alpha}}));
}

TSharedPtr<FJsonValue> Dispatcher(const FString &Name, TArray<TSharedPtr<FJsonValue>> Params) {
  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
  Out->SetStringField(TEXT("name"), Name);
  Out->SetArrayField(TEXT("parameters"), Params);
  return MakeShared<FJsonValueObject>(Out);
}
} // namespace

McpRecipeSteps::FSteps ShootFunction(const FString &Muzzle) {
  using namespace McpRecipeSteps;
  FWriter W(TEXT("wo"), TEXT("$fwo.then"));
  const FString Eyes = W.Id();
  W.S.Call(Eyes, TEXT("GetActorEyesViewPoint"), ActorClass);
  const FString Origin = Muzzle.IsEmpty() ? FWriter::PinOf(Eyes, TEXT("OutLocation"))
                                          : W.Pure(TEXT("GetSocketLocation"), TEXT("/Script/Engine.SceneComponent"), {{TEXT("self"), W.Get(Muzzle)}, {TEXT("InSocketName"), TEXT("Muzzle")}});
  const FString Aim = W.Pure(TEXT("GetBaseAimRotation"), TEXT("/Script/Engine.Pawn"), {});
  const FString Launch = W.Pure(TEXT("ComposeRotators"), MathLib, {{TEXT("A"), W.Pure(TEXT("MakeRotator"), MathLib, {{TEXT("Pitch"), W.Get(Vars::Zero)}})}, {TEXT("B"), Aim}});
  const FString Way = W.Pure(TEXT("RandomUnitVectorInConeInDegrees"), MathLib,
                             {{TEXT("ConeDir"), W.Pure(TEXT("GetForwardVector"), MathLib, {{TEXT("InRot"), Launch}})}, {TEXT("ConeHalfAngleInDegrees"), W.Get(Vars::Spread)}});
  // The cone's draw is random: held once, so the event, the spawn and the trace all take the same line.
  W.Set(Vars::Direction, Way);
  W.Set(Vars::Origin, Origin);
  const FString Dir = W.Get(Vars::Direction);
  const FString From = W.Get(Vars::Origin);
  const FString Fired = W.Id();
  W.Do(W.S.Node(Fired, TEXT("CallDelegate"), TEXT("OnWeaponFired")), Fired, {{TEXT("Shot"), W.Get(Vars::Shot)}, {TEXT("Direction"), Dir}});
  const FString Trace = W.If(W.Pure(TEXT("IsValidClass"), SystemLib, {{TEXT("Class"), W.Get(Vars::Projectile)}}));
  const FString Place = W.Pure(TEXT("MakeTransform"), MathLib, {{TEXT("Location"), From}, {TEXT("Rotation"), W.Pure(TEXT("Conv_VectorToRotator"), MathLib, {{TEXT("InVec"), Dir}})}});
  const FString Round = W.Call(TEXT("BeginDeferredActorSpawnFromClass"), StaticsLib, {{TEXT("ActorClass"), W.Get(Vars::Projectile)}, {TEXT("SpawnTransform"), Place},
                                                                                       {TEXT("CollisionHandlingOverride"), TEXT("AlwaysSpawn")}, {TEXT("Owner"), W.Self()}});
  W.Call(TEXT("FinishSpawningActor"), StaticsLib, {{TEXT("Actor"), FWriter::PinOf(Round, TEXT("ReturnValue"))}, {TEXT("SpawnTransform"), Place}});
  const TArray<FString> Spawned = W.Open;

  // The ballistic trace.
  W.Open = {Trace};
  W.Set(Vars::TraceDone, TEXT("false"));
  const FString Speed = W.Get(Vars::Speed);
  // Traced as long as the round lives (as the model flies it: Life, else 10 s), no longer than it takes to cross the range.
  const FString Lives = W.Pure(TEXT("SelectFloat"), MathLib, {{TEXT("A"), W.Get(Vars::Life)}, {TEXT("B"), TEXT("10.0")},
                               {TEXT("bPickA"), W.Op(TEXT("Greater_DoubleDouble"), W.Get(Vars::Life), TEXT("0.0"))}});
  const FString Crossing = W.Op(TEXT("Divide_DoubleDouble"), W.Op(TEXT("Multiply_DoubleDouble"), W.Get(Vars::Range), TEXT("1.1")), Speed);
  const FString Dt = W.Op(TEXT("Divide_DoubleDouble"), W.Pure(TEXT("FMin"), MathLib, {{TEXT("A"), Crossing}, {TEXT("B"), Lives}}), Num(MaxSegments));
  const FString Velocity = W.Pure(TEXT("Multiply_VectorFloat"), MathLib, {{TEXT("A"), Dir}, {TEXT("B"), Speed}});
  const FString Gravity = W.Pure(TEXT("MakeVector"), MathLib, {{TEXT("Z"), W.Op(TEXT("Multiply_DoubleDouble"), W.Get(Vars::GravityZ), TEXT("0.5"))}});
  W.ForEach(W.Get(Vars::Segments), [&](const FString &Each) {
    const FString Skip = W.If(W.Pure(TEXT("Not_PreBool"), MathLib, {{TEXT("A"), W.Get(Vars::TraceDone)}}));
    const FString T0 = W.Op(TEXT("Multiply_DoubleDouble"), W.Pure(TEXT("Conv_IntToDouble"), MathLib, {{TEXT("InInt"), Each}}), Dt);
    const FString T1 = W.Op(TEXT("Add_DoubleDouble"), T0, Dt);
    auto At = [&](const FString &T) {
      const FString Fall = W.Pure(TEXT("Multiply_VectorFloat"), MathLib, {{TEXT("A"), Gravity}, {TEXT("B"), W.Op(TEXT("Multiply_DoubleDouble"), T, T)}});
      return W.Op(TEXT("Add_VectorVector"), W.Op(TEXT("Add_VectorVector"), From, W.Pure(TEXT("Multiply_VectorFloat"), MathLib, {{TEXT("A"), Velocity}, {TEXT("B"), T}})), Fall);
    };
    const FString Hit = W.Call(TEXT("LineTraceSingle"), SystemLib, {{TEXT("Start"), At(T0)}, {TEXT("End"), At(T1)}, {TEXT("TraceChannel"), TEXT("TraceTypeQuery1")}, {TEXT("bIgnoreSelf"), TEXT("true")}});
    const FString Missed = W.If(FWriter::PinOf(Hit, TEXT("ReturnValue")));
    auto Part = [&](const TCHAR *Name) { return W.Pure(TEXT("BreakHitResult"), StaticsLib, {{TEXT("Hit"), FWriter::PinOf(Hit, TEXT("OutHit"))}}, Name); };
    W.Set(Vars::TraceDone, TEXT("true"));
    W.Set(Vars::LastHit, Part(TEXT("ImpactPoint")));
    const FString Distance = W.Op(TEXT("Multiply_DoubleDouble"), W.Op(TEXT("Add_DoubleDouble"), T0, W.Op(TEXT("Multiply_DoubleDouble"), Part(TEXT("Time")), Dt)), Speed);
    W.Call(TEXT("ApplyDamage"), StaticsLib, {{TEXT("DamagedActor"), Part(TEXT("HitActor"))}, {TEXT("BaseDamage"), DamageAt(W, Distance)},
                                              {TEXT("EventInstigator"), W.Pure(TEXT("GetController"), TEXT("/Script/Engine.Pawn"), {})}, {TEXT("DamageCauser"), W.Self()}});
    const FString Told = W.Id();
    W.Do(W.S.Node(Told, TEXT("CallDelegate"), TEXT("OnWeaponHit")), Told, {{TEXT("Victim"), Part(TEXT("HitActor"))}, {TEXT("Point"), Part(TEXT("ImpactPoint"))}});
    W.Open.Append({Skip, Missed});
  });
  W.Open.Append(Spawned);
  return W.S;
}

TSharedPtr<FJsonObject> Recipe(const FSpec &Spec, const FString &Muzzle, double Zero) {
  using namespace McpRecipeSteps;
  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
  Out->SetStringField(TEXT("description"), TEXT("Weapon handling: fire modes at an exact rate, a magazine, a recoil pattern, spread and zeroed ballistic shots."));
  Out->SetStringField(TEXT("tag"), TEXT("WeaponHandling"));
  Out->SetArrayField(TEXT("variables"), Variables(Spec, Zero));
  Out->SetArrayField(TEXT("dispatchers"), {Dispatcher(TEXT("OnWeaponFired"), {Pin(TEXT("Shot"), TEXT("Int")), Pin(TEXT("Direction"), TEXT("Vector"))}),
                                           Dispatcher(TEXT("OnWeaponHit"), {Pin(TEXT("Victim"), ActorType), Pin(TEXT("Point"), TEXT("Vector"))})});
  Out->SetArrayField(TEXT("functions"), {Function(TEXT("fwo"), TEXT("WeaponShoot"), {}, {}, false, ShootFunction(Muzzle)),
                                         Function(TEXT("fwf"), TEXT("WeaponFire"), {}, {}, false, FireFunction()),
                                         Function(TEXT("fws"), TEXT("WeaponStep"), {Pin(TEXT("Fire"), TEXT("Bool")), Pin(TEXT("Reload"), TEXT("Bool"))}, {}, false, StepFunction())});
  const TSharedPtr<FJsonObject> Hook = MakeShared<FJsonObject>();
  Hook->SetStringField(TEXT("id"), TEXT("wbBegin"));
  Hook->SetStringField(TEXT("event"), TEXT("BeginPlay"));
  Out->SetArrayField(TEXT("hooks"), {MakeShared<FJsonValueObject>(Hook)});
  Out->SetArrayField(TEXT("eventGraph"), EventGraph());
  return Out;
}

namespace {
TSharedPtr<FJsonObject> KeyRecipe(const FString &Tag, const FString &Key, TFunctionRef<void(McpRecipeSteps::FWriter &W, const FString &Id)> Wire) {
  using namespace McpRecipeSteps;
  const FString Id = Tag.ToLower();
  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
  Out->SetStringField(TEXT("description"), TEXT("Weapon handling: a key."));
  Out->SetStringField(TEXT("tag"), Tag);
  const TSharedPtr<FJsonObject> Binding = MakeShared<FJsonObject>();
  Binding->SetStringField(TEXT("id"), Id);
  Binding->SetStringField(TEXT("key"), Key);
  Out->SetObjectField(TEXT("input"), Binding);
  FWriter W(Id + TEXT("g"), FWriter::PinOf(Id, TEXT("Started")));
  Wire(W, Id);
  Out->SetArrayField(TEXT("eventGraph"), W.S.Out);
  return Out;
}
} // namespace

TSharedPtr<FJsonObject> FireRecipe(const FString &Key) {
  using namespace McpRecipeSteps;
  return KeyRecipe(TEXT("WeaponFireKey"), Key, [](FWriter &W, const FString &Id) {
    W.Set(Vars::FireDown, TEXT("true"));
    W.Set(Vars::Tapped, TEXT("true"));
    W.Open = {FWriter::PinOf(Id, TEXT("Completed"))};
    W.Set(Vars::FireDown, TEXT("false"));
  });
}

TSharedPtr<FJsonObject> ReloadRecipe(const FString &Key) {
  return KeyRecipe(TEXT("WeaponReloadKey"), Key, [](McpRecipeSteps::FWriter &W, const FString &) { W.Set(Vars::ReloadPending, TEXT("true")); });
}
} // namespace McpWeapon
