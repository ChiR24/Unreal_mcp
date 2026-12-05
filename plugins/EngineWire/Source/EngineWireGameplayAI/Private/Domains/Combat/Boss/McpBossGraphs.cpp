// Copyright (c) 2025 EngineWire Contributors
// The boss's graphs in plain nodes, each the model's function (McpBossModel.cpp) operation for operation:
//   BossStep: a phase change (when not in a transition and health is at or below the next phase's share), else one
//   step of the current stage, and on its end the next: the telegraph (OnBossTelegraph), the strike (Apply Radial
//   Damage from the boss, full damage within the radius; OnBossAttack), the recovery, the idle, the next slot.
//   BossHurt(Damage, Causer): health falls unless the boss is beaten, in a transition (an unengaged boss waits in
//   its intro, so it cannot be hurt before the fight), or hurt by itself (OnBossHurt; OnBossDefeated at none).
// The event graph: BeginPlay sets the fight up (full health, the first phase's intro) and starts a 0.1 s looping timer
// on BossTick: an engaged boss steps, any other waits for the first player within the engage radius. AnyDamage hurts.
#include "Domains/Combat/Boss/McpBoss.h"
#include "Domains/Combat/Boss/McpBossVars.h"

namespace McpBoss {
namespace {
const FString Category = TEXT("Boss");

FString IntEq(McpRecipeSteps::FWriter &W, const FString &A, const TCHAR *B) { return W.Op(TEXT("EqualEqual_IntInt"), A, B); }
FString Not(McpRecipeSteps::FWriter &W, const FString &A) { return W.Pure(TEXT("Not_PreBool"), McpRecipeSteps::MathLib, {{TEXT("A"), A}}); }
FString Slot(McpRecipeSteps::FWriter &W) { return W.Op(TEXT("Add_IntInt"), W.At(Vars::Start, W.Get(Vars::Phase)), W.Get(Vars::Slot)); }
FString Current(McpRecipeSteps::FWriter &W) { return W.At(Vars::LoopAttack, Slot(W)); }
void Tell(McpRecipeSteps::FWriter &W, const TCHAR *Dispatcher, const TArray<TPair<FString, FString>> &Inputs) {
  const FString Id = W.Id();
  W.Do(W.S.Node(Id, TEXT("CallDelegate"), Dispatcher), Id, Inputs);
}

// The telegraph of the slot's attack begins.
void Warn(McpRecipeSteps::FWriter &W) {
  W.Set(Vars::Stage, TEXT("0"));
  W.Set(Vars::Left, W.At(Vars::Tele, Current(W)));
  W.Set(Vars::Warned, Current(W));
  Tell(W, TEXT("OnBossTelegraph"), {{TEXT("Attack"), W.Get(Vars::Warned)}});
}

McpRecipeSteps::FSteps StepFunction() {
  using namespace McpRecipeSteps;
  FWriter W(TEXT("bs"), TEXT("$fbs.then"));
  W.Set(Vars::Fired, TEXT("-1"));
  W.Set(Vars::Warned, TEXT("-1"));
  W.Set(Vars::Turned, TEXT("false"));
  W.If(Not(W, W.Get(Vars::Dead))); // a beaten boss does nothing
  const FString Count = W.Pure(TEXT("Array_Length"), ArrayLib, {{TEXT("TargetArray"), W.Get(Vars::Below)}});
  const FString Next = W.Op(TEXT("Add_IntInt"), W.Get(Vars::Phase), TEXT("1"));
  const FString Share = W.At(Vars::Below, W.Op(TEXT("Min"), Next, W.Op(TEXT("Subtract_IntInt"), Count, TEXT("1"))));
  const FString Turn = W.Op(TEXT("BooleanAND"), W.Op(TEXT("BooleanAND"), W.Op(TEXT("NotEqual_IntInt"), W.Get(Vars::Stage), TEXT("4")), W.Op(TEXT("Less_IntInt"), Next, Count)),
                            W.Op(TEXT("LessEqual_DoubleDouble"), W.Get(Vars::Health), W.Op(TEXT("Multiply_DoubleDouble"), Share, W.Get(Vars::MaxHealth))));
  const FString Stay = W.If(Turn);
  W.Set(Vars::Phase, W.Op(TEXT("Add_IntInt"), W.Get(Vars::Phase), TEXT("1")));
  W.Set(Vars::Slot, TEXT("0"));
  W.Set(Vars::Turned, TEXT("true"));
  const FString Straight = W.If(W.Op(TEXT("Greater_IntInt"), W.At(Vars::Transition, W.Get(Vars::Phase)), TEXT("0")));
  W.Set(Vars::Stage, TEXT("4"));
  W.Set(Vars::Left, W.At(Vars::Transition, W.Get(Vars::Phase)));
  const TArray<FString> Shown = W.Open;
  W.Open = {Straight};
  Warn(W);
  W.Open.Append(Shown);
  Tell(W, TEXT("OnBossPhase"), {{TEXT("Phase"), W.Get(Vars::Phase)}});

  W.Open = {Stay};
  W.Set(Vars::Left, W.Op(TEXT("Subtract_IntInt"), W.Get(Vars::Left), TEXT("1")));
  W.If(W.Op(TEXT("LessEqual_IntInt"), W.Get(Vars::Left), TEXT("0"))); // the stage goes on
  const FString NotIntro = W.If(IntEq(W, W.Get(Vars::Stage), TEXT("4")));
  Warn(W);
  W.Open = {NotIntro};
  const FString NotTelegraph = W.If(IntEq(W, W.Get(Vars::Stage), TEXT("0")));
  W.Set(Vars::Stage, TEXT("1"));
  W.Set(Vars::Left, W.At(Vars::Active, Current(W)));
  W.Set(Vars::Fired, Current(W));
  W.Call(TEXT("ApplyRadialDamage"), StaticsLib, {{TEXT("BaseDamage"), W.At(Vars::Damage, W.Get(Vars::Fired))}, {TEXT("Origin"), W.Pure(TEXT("K2_GetActorLocation"), ActorClass, {})},
                                                {TEXT("DamageRadius"), W.At(Vars::Radius, W.Get(Vars::Fired))}, {TEXT("DamageCauser"), W.Self()}, {TEXT("bDoFullDamage"), TEXT("true")}});
  Tell(W, TEXT("OnBossAttack"), {{TEXT("Attack"), W.Get(Vars::Fired)}});
  W.Open = {NotTelegraph};
  const FString NotActive = W.If(IntEq(W, W.Get(Vars::Stage), TEXT("1")));
  W.Set(Vars::Stage, TEXT("2"));
  W.Set(Vars::Left, W.At(Vars::Recovery, Current(W)));
  W.Open = {NotActive};
  const FString Idle = W.At(Vars::LoopIdle, Slot(W));
  const FString Onward = W.If(W.Op(TEXT("BooleanAND"), IntEq(W, W.Get(Vars::Stage), TEXT("2")), W.Op(TEXT("Greater_IntInt"), Idle, TEXT("0"))));
  W.Set(Vars::Stage, TEXT("3"));
  W.Set(Vars::Left, W.At(Vars::LoopIdle, Slot(W)));
  W.Open = {Onward};
  W.Set(Vars::Slot, W.Op(TEXT("Percent_IntInt"), W.Op(TEXT("Add_IntInt"), W.Get(Vars::Slot), TEXT("1")), W.At(Vars::Length, W.Get(Vars::Phase))));
  Warn(W);
  return W.S;
}

McpRecipeSteps::FSteps HurtFunction() {
  using namespace McpRecipeSteps;
  FWriter W(TEXT("bh"), TEXT("$fbh.then"));
  const FString Damage = TEXT("$fbh.Damage");
  const FString Self = W.Pure(TEXT("EqualEqual_ObjectObject"), MathLib, {{TEXT("A"), TEXT("$fbh.Causer")}, {TEXT("B"), W.Self()}});
  const FString Ignored = W.Op(TEXT("BooleanOR"), W.Op(TEXT("BooleanOR"), W.Get(Vars::Dead), IntEq(W, W.Get(Vars::Stage), TEXT("4"))),
                               W.Op(TEXT("BooleanOR"), W.Op(TEXT("LessEqual_DoubleDouble"), Damage, TEXT("0.0")), Self));
  W.If(Not(W, Ignored));
  W.Set(Vars::Health, W.Op(TEXT("FMax"), TEXT("0.0"), W.Op(TEXT("Subtract_DoubleDouble"), W.Get(Vars::Health), Damage)));
  Tell(W, TEXT("OnBossHurt"), {{TEXT("Health"), W.Get(Vars::Health)}});
  W.If(W.Op(TEXT("LessEqual_DoubleDouble"), W.Get(Vars::Health), TEXT("0.0")));
  W.Set(Vars::Dead, TEXT("true"));
  Tell(W, TEXT("OnBossDefeated"), {});
  return W.S;
}

TArray<TSharedPtr<FJsonValue>> EventGraph() {
  using namespace McpRecipeSteps;
  FWriter W(TEXT("bg"), TEXT("$bbBegin.then"));
  W.Set(Vars::Health, W.Get(Vars::MaxHealth));
  for (const TCHAR *Zero : {Vars::Phase, Vars::Slot}) {
    W.Set(Zero, TEXT("0"));
  }
  W.Set(Vars::Stage, TEXT("4"));
  W.Set(Vars::Left, W.Op(TEXT("Max"), W.At(Vars::Transition, TEXT("0")), TEXT("1")));
  W.Set(Vars::Fired, TEXT("-1"));
  W.Set(Vars::Warned, TEXT("-1"));
  W.Set(Vars::Dead, TEXT("false"));
  W.Set(Vars::Turned, TEXT("false"));
  W.Set(Vars::Engaged, W.Op(TEXT("LessEqual_DoubleDouble"), W.Get(Vars::EngageRadius), TEXT("0.0")));
  const FString Waits = W.If(W.Get(Vars::Engaged));
  Tell(W, TEXT("OnBossEngaged"), {});
  W.Open.Add(Waits);
  const FString Timer = W.Call(TEXT("K2_SetTimerDelegate"), SystemLib, {{TEXT("Time"), Num(StepSeconds)}, {TEXT("bLooping"), TEXT("true")}});
  const TSharedPtr<FJsonObject> Tick = W.S.Node(TEXT("bgTick"), TEXT("CreateDelegate"), TEXT("K2_SetTimerDelegate"), SystemLib);
  Tick->SetStringField(TEXT("pinName"), TEXT("Delegate"));
  Tick->SetStringField(TEXT("eventName"), TEXT("BossTick"));
  W.S.Link(TEXT("$bgTick.OutputDelegate"), FWriter::PinOf(Timer, TEXT("Delegate")));

  W.Open = {TEXT("$bgTick_event.then")};
  const FString Waiting = W.If(W.Get(Vars::Engaged));
  W.Call(TEXT("BossStep"), FString(), {});
  W.Open = {Waiting};
  const FString Pawn = W.Pure(TEXT("GetPlayerPawn"), StaticsLib, {{TEXT("PlayerIndex"), TEXT("0")}});
  W.If(W.Op(TEXT("BooleanAND"), W.Pure(TEXT("IsValid"), SystemLib, {{TEXT("Object"), Pawn}}),
            W.Op(TEXT("LessEqual_DoubleDouble"), W.Pure(TEXT("GetDistanceTo"), ActorClass, {{TEXT("OtherActor"), Pawn}}), W.Get(Vars::EngageRadius))));
  W.Set(Vars::Engaged, TEXT("true"));
  Tell(W, TEXT("OnBossEngaged"), {});

  W.Open = {TEXT("$bhDamage.then")};
  W.Call(TEXT("BossHurt"), FString(), {{TEXT("Damage"), TEXT("$bhDamage_event.Damage")}, {TEXT("Causer"), TEXT("$bhDamage_event.DamageCauser")}});
  return W.S.Out;
}

TArray<TSharedPtr<FJsonValue>> Variables(const FSpec &S) {
  using namespace McpRecipeSteps;
  TArray<FString> Names, Phases;
  TArray<int32> Tele, Active, Recovery, Punish, Transition, Start, Length, LoopAttack, LoopIdle;
  TArray<double> Damage, Radius, Below;
  for (const FAttack &A : S.Attacks) {
    Names.Add(A.Name);
    Tele.Add(A.Tele);
    Active.Add(A.Active);
    Recovery.Add(A.Recovery);
    Punish.Add(A.bPunish ? 1 : 0);
    Damage.Add(A.Damage);
    Radius.Add(A.Radius);
  }
  for (const FPhase &P : S.Phases) {
    Phases.Add(P.Name);
    Below.Add(P.Below);
    Transition.Add(P.Transition);
    Start.Add(LoopAttack.Num());
    Length.Add(P.Loop.Num());
    for (const FSlot &Each : P.Loop) {
      LoopAttack.Add(Each.Attack);
      LoopIdle.Add(Each.Idle);
    }
  }
  TArray<TSharedPtr<FJsonValue>> Out = {Variable(Vars::MaxHealth, TEXT("Double"), Num(S.MaxHealth), true, Category),
                                        Variable(Vars::EngageRadius, TEXT("Double"), Num(S.EngageRadius), true, Category),
                                        Strings(Vars::AttackName, Names, Category), Strings(Vars::PhaseName, Phases, Category),
                                        Reals(Vars::Damage, Damage, Category), Reals(Vars::Radius, Radius, Category), Reals(Vars::Below, Below, Category)};
  for (const TPair<const TCHAR *, TArray<int32> *> &Each : TArray<TPair<const TCHAR *, TArray<int32> *>>{
           {Vars::Tele, &Tele}, {Vars::Active, &Active}, {Vars::Recovery, &Recovery}, {Vars::Punish, &Punish}, {Vars::Transition, &Transition},
           {Vars::Start, &Start}, {Vars::Length, &Length}, {Vars::LoopAttack, &LoopAttack}, {Vars::LoopIdle, &LoopIdle}}) {
    Out.Add(Ints(Each.Key, *Each.Value, Category));
  }
  const FRules &R = S.Rules;
  Out.Add(Ints(Vars::Rules, {R.MinTelegraph, R.MinGap, R.MinPunish, R.MinLoop, R.MaxLoop, R.MaxIdle}, Category));
  Out.Add(Variable(Vars::Health, TEXT("Double"), FString(), false, Category));
  for (const TCHAR *Name : {Vars::Phase, Vars::Slot, Vars::Stage, Vars::Left, Vars::Fired, Vars::Warned}) {
    Out.Add(Variable(Name, TEXT("Int"), FString(), false, Category));
  }
  for (const TCHAR *Name : {Vars::Dead, Vars::Turned, Vars::Engaged}) {
    Out.Add(Variable(Name, TEXT("Bool"), FString(), false, Category));
  }
  return Out;
}

TSharedPtr<FJsonValue> Dispatcher(const TCHAR *Name, TArray<TSharedPtr<FJsonValue>> Parameters) {
  const TSharedPtr<FJsonObject> D = MakeShared<FJsonObject>();
  D->SetStringField(TEXT("name"), Name);
  D->SetArrayField(TEXT("parameters"), Parameters);
  return MakeShared<FJsonValueObject>(D);
}
TSharedPtr<FJsonValue> Hook(const TCHAR *Id, const TCHAR *Event) {
  const TSharedPtr<FJsonObject> H = MakeShared<FJsonObject>();
  H->SetStringField(TEXT("id"), Id);
  H->SetStringField(TEXT("event"), Event);
  return MakeShared<FJsonValueObject>(H);
}
} // namespace

TSharedPtr<FJsonObject> Recipe(const FSpec &Spec) {
  using namespace McpRecipeSteps;
  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
  Out->SetStringField(TEXT("description"), TEXT("Boss encounter: health in phases, each a scheduled loop of telegraphed attacks."));
  Out->SetStringField(TEXT("tag"), TEXT("BossEncounter"));
  Out->SetArrayField(TEXT("variables"), Variables(Spec));
  Out->SetArrayField(TEXT("dispatchers"), {Dispatcher(TEXT("OnBossEngaged"), {}), Dispatcher(TEXT("OnBossPhase"), {Pin(TEXT("Phase"), TEXT("Int"))}),
                                           Dispatcher(TEXT("OnBossTelegraph"), {Pin(TEXT("Attack"), TEXT("Int"))}), Dispatcher(TEXT("OnBossAttack"), {Pin(TEXT("Attack"), TEXT("Int"))}),
                                           Dispatcher(TEXT("OnBossHurt"), {Pin(TEXT("Health"), TEXT("Double"))}), Dispatcher(TEXT("OnBossDefeated"), {})});
  Out->SetArrayField(TEXT("functions"), {Function(TEXT("fbs"), TEXT("BossStep"), {}, {}, false, StepFunction()),
                                         Function(TEXT("fbh"), TEXT("BossHurt"), {Pin(TEXT("Damage"), TEXT("Double")), Pin(TEXT("Causer"), TEXT("Object:/Script/Engine.Actor"))}, {}, false, HurtFunction())});
  Out->SetArrayField(TEXT("hooks"), {Hook(TEXT("bbBegin"), TEXT("BeginPlay")), Hook(TEXT("bhDamage"), TEXT("AnyDamage"))});
  Out->SetArrayField(TEXT("eventGraph"), EventGraph());
  return Out;
}
} // namespace McpBoss
