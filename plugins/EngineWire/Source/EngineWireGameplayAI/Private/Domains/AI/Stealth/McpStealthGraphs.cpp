// Copyright (c) 2025 EngineWire Contributors
// The guard's graphs in plain nodes, each the model's function (McpStealthModel.cpp) operation for operation:
//   StealthPose: the patrol (or the scan of a standing guard) at StealthTime, set on the actor.
//   StealthSee: the target's sight into StealthSeen (range, cone, posture, then a Visibility trace), and where it was
//   seen into StealthLastKnown.
//   StealthStep(Seen): alertness and state; OnStealthStateChanged(State, Alertness) when the state changes.
// The event graph: BeginPlay keeps where the guard was placed and starts a 0.1 s looping timer on StealthTick: an
// unaware guard's patrol clock runs and it is posed, any other stands and faces the last place it saw the target; then
// it looks, and steps.
#include "Domains/AI/Stealth/McpStealth.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/AI/Stealth/McpStealthVars.h"

namespace McpStealth {
namespace {
const FString Category = TEXT("Stealth");
const TCHAR *const PawnLib = TEXT("/Script/Engine.Pawn");

TSharedPtr<FJsonValue> Tunable(const TCHAR *Name, const TCHAR *Type, const FString &Value) { return McpRecipeSteps::Variable(Name, Type, Value, true, Category); }
TSharedPtr<FJsonValue> State(const TCHAR *Name, const TCHAR *Type, const FString &Value = FString()) { return McpRecipeSteps::Variable(Name, Type, Value, false, Category); }
FString D(McpRecipeSteps::FWriter &W, const TCHAR *Fn, const FString &A, const FString &B) { return W.Op(Fn, A, B); }
FString Mul(McpRecipeSteps::FWriter &W, const FString &A, const FString &B) { return D(W, TEXT("Multiply_DoubleDouble"), A, B); }
FString Add(McpRecipeSteps::FWriter &W, const FString &A, const FString &B) { return D(W, TEXT("Add_DoubleDouble"), A, B); }
FString Sub(McpRecipeSteps::FWriter &W, const FString &A, const FString &B) { return D(W, TEXT("Subtract_DoubleDouble"), A, B); }
FString Div(McpRecipeSteps::FWriter &W, const FString &A, const FString &B) { return D(W, TEXT("Divide_DoubleDouble"), A, B); }
FString Clamp(McpRecipeSteps::FWriter &W, const FString &V, const FString &Min, const FString &Max) {
  return W.Pure(TEXT("FClamp"), McpRecipeSteps::MathLib, {{TEXT("Value"), V}, {TEXT("Min"), Min}, {TEXT("Max"), Max}});
}
FString Part(McpRecipeSteps::FWriter &W, const FString &Vector, const TCHAR *Axis) { return W.Pure(TEXT("BreakVector"), McpRecipeSteps::MathLib, {{TEXT("InVec"), Vector}}, Axis); }
FString Atan2(McpRecipeSteps::FWriter &W, const FString &From, const FString &To) {
  return W.Pure(TEXT("DegAtan2"), McpRecipeSteps::MathLib, {{TEXT("Y"), Sub(W, Part(W, To, TEXT("Y")), Part(W, From, TEXT("Y")))}, {TEXT("X"), Sub(W, Part(W, To, TEXT("X")), Part(W, From, TEXT("X")))}});
}
FString Sin(McpRecipeSteps::FWriter &W, const FString &A) { return W.Pure(TEXT("Sin"), McpRecipeSteps::MathLib, {{TEXT("A"), A}}); }
FString Yawed(McpRecipeSteps::FWriter &W, const FString &Yaw) { return W.Pure(TEXT("MakeRotator"), McpRecipeSteps::MathLib, {{TEXT("Yaw"), Yaw}}); }
FString Distance(McpRecipeSteps::FWriter &W, const FString &A, const FString &B) { return W.Pure(TEXT("Vector_Distance"), McpRecipeSteps::MathLib, {{TEXT("V1"), A}, {TEXT("V2"), B}}); }
FString Location(McpRecipeSteps::FWriter &W) { return W.Pure(TEXT("K2_GetActorLocation"), McpRecipeSteps::ActorClass, {}); }
FString IntEq(McpRecipeSteps::FWriter &W, const FString &A, const TCHAR *B) { return W.Op(TEXT("EqualEqual_IntInt"), A, B); }
// The index pin of a ForEach whose element pin is Element.
FString IndexOf(const FString &Element) { return Element.Replace(TEXT("Array Element"), TEXT("Array Index")); }
} // namespace

McpRecipeSteps::FSteps PoseFunction() {
  using namespace McpRecipeSteps;
  FWriter W(TEXT("sp"), TEXT("$fsp.then"));
  const FString Count = W.Pure(TEXT("Array_Length"), ArrayLib, {{TEXT("TargetArray"), W.Get(Vars::Route)}});
  const FString Stands = W.If(W.Op(TEXT("GreaterEqual_IntInt"), Count, TEXT("2")));
  auto NextOf = [&](const FString &Element) { return W.At(Vars::Route, W.Op(TEXT("Percent_IntInt"), W.Op(TEXT("Add_IntInt"), IndexOf(Element), TEXT("1")), Count)); };
  W.Set(Vars::Cycle, TEXT("0.0"));
  W.ForEach(W.Get(Vars::Route), [&](const FString &Each) {
    W.Set(Vars::Cycle, Add(W, W.Get(Vars::Cycle), Add(W, W.Get(Vars::Wait), Div(W, Distance(W, Each, NextOf(Each)), W.Get(Vars::Speed)))));
  });
  const FString Tau = W.Pure(TEXT("Percent_FloatFloat"), MathLib, {{TEXT("A"), Add(W, W.Get(Vars::Time), W.Get(Vars::Phase))}, {TEXT("B"), W.Get(Vars::Cycle)}});
  W.Set(Vars::Into, Tau); // tau, until the leg is found: then the time into it
  W.Set(Vars::Cycle, TEXT("0.0")); // from here the time the legs before take
  W.Set(Vars::Found, TEXT("false"));
  W.ForEach(W.Get(Vars::Route), [&](const FString &Each) {
    const FString Next = NextOf(Each);
    const FString Dur = Div(W, Distance(W, Each, Next), W.Get(Vars::Speed));
    const FString Leg = Add(W, W.Get(Vars::Wait), Dur);
    const FString Here = W.Op(TEXT("BooleanOR"), W.Op(TEXT("Less_DoubleDouble"), W.Get(Vars::Into), Add(W, W.Get(Vars::Cycle), Leg)),
                              W.Op(TEXT("EqualEqual_IntInt"), IndexOf(Each), W.Op(TEXT("Subtract_IntInt"), Count, TEXT("1"))));
    const FString Skip = W.If(W.Op(TEXT("BooleanAND"), W.Pure(TEXT("Not_PreBool"), MathLib, {{TEXT("A"), W.Get(Vars::Found)}}), Here));
    W.Set(Vars::Found, TEXT("true"));
    W.Set(Vars::Into, Sub(W, W.Get(Vars::Into), W.Get(Vars::Cycle)));
    const FString Seg = Atan2(W, Each, Next);
    const FString Walking = W.If(W.Op(TEXT("Less_DoubleDouble"), W.Get(Vars::Into), W.Get(Vars::Wait)));
    W.Set(Vars::At, Each);
    W.Set(Vars::Yaw, Add(W, Seg, Mul(W, W.Get(Vars::ScanAngle), Sin(W, Mul(W, Num(UE_DOUBLE_TWO_PI), Div(W, W.Get(Vars::Into), W.Get(Vars::Wait)))))));
    const TArray<FString> Waited = W.Open;
    W.Open = {Walking};
    const FString Alpha = Clamp(W, Div(W, Sub(W, W.Get(Vars::Into), W.Get(Vars::Wait)), Dur), TEXT("0.0"), TEXT("1.0"));
    W.Set(Vars::At, W.Op(TEXT("Add_VectorVector"), Each, W.Pure(TEXT("Multiply_VectorFloat"), MathLib, {{TEXT("A"), W.Op(TEXT("Subtract_VectorVector"), Next, Each)}, {TEXT("B"), Alpha}})));
    W.Set(Vars::Yaw, Seg);
    W.Open.Append(Waited);
    W.Open.Add(Skip);
    W.Set(Vars::Cycle, Add(W, W.Get(Vars::Cycle), Leg));
  });
  const FString Up = W.Pure(TEXT("MakeVector"), MathLib, {{TEXT("Z"), W.Get(Vars::GroundOffset)}});
  W.Call(TEXT("K2_SetActorLocationAndRotation"), ActorClass, {{TEXT("NewLocation"), W.Op(TEXT("Add_VectorVector"), W.Get(Vars::At), Up)},
                                                               {TEXT("NewRotation"), Yawed(W, W.Get(Vars::Yaw))}, {TEXT("bTeleport"), TEXT("true")}});
  const TArray<FString> Patrolled = W.Open;

  // A standing guard scans about where it was placed.
  W.Open = {Stands};
  const FString Still = W.If(W.Op(TEXT("BooleanAND"), W.Op(TEXT("Greater_DoubleDouble"), W.Get(Vars::ScanAngle), TEXT("0.0")),
                                  W.Op(TEXT("Greater_DoubleDouble"), W.Get(Vars::ScanPeriod), TEXT("0.0"))));
  const FString Phase = Div(W, Add(W, W.Get(Vars::Time), W.Get(Vars::Phase)), W.Get(Vars::ScanPeriod));
  W.Set(Vars::Yaw, Add(W, W.Get(Vars::BaseYaw), Mul(W, W.Get(Vars::ScanAngle), Sin(W, Mul(W, Num(UE_DOUBLE_TWO_PI), Phase)))));
  const TArray<FString> Scanned = W.Open;
  W.Open = {Still};
  W.Set(Vars::Yaw, W.Get(Vars::BaseYaw));
  W.Open.Append(Scanned);
  W.Call(TEXT("K2_SetActorRotation"), ActorClass, {{TEXT("NewRotation"), Yawed(W, W.Get(Vars::Yaw))}, {TEXT("bTeleportPhysics"), TEXT("true")}});
  W.Open.Append(Patrolled);
  return W.S;
}

McpRecipeSteps::FSteps SeeFunction() {
  using namespace McpRecipeSteps;
  FWriter W(TEXT("sv"), TEXT("$fsv.then"));
  W.Set(Vars::Seen, TEXT("0.0"));
  const FString Watched = TEXT("StealthWatched");
  W.Set(Watched, W.Get(Vars::Target));
  FString Skip = W.If(W.Pure(TEXT("Not_PreBool"), MathLib, {{TEXT("A"), W.Pure(TEXT("IsValid"), SystemLib, {{TEXT("Object"), W.Get(Watched)}})}}));
  W.Set(Watched, W.Pure(TEXT("GetPlayerPawn"), StaticsLib, {{TEXT("PlayerIndex"), TEXT("0")}}));
  W.Open.Add(Skip);
  const FString Nobody = W.If(W.Pure(TEXT("IsValid"), SystemLib, {{TEXT("Object"), W.Get(Watched)}}));
  const FString Eye = W.Op(TEXT("Add_VectorVector"), Location(W), W.Pure(TEXT("MakeVector"), MathLib, {{TEXT("Z"), W.Get(Vars::EyeHeight)}}));
  const FString To = W.Pure(TEXT("K2_GetActorLocation"), ActorClass, {{TEXT("self"), W.Get(Watched)}});
  const FString Range = Sub(W, TEXT("1.0"), Clamp(W, Div(W, Sub(W, Distance(W, Eye, To), W.Get(Vars::Near)), Sub(W, W.Get(Vars::Far), W.Get(Vars::Near))), TEXT("0.0"), TEXT("1.0")));
  const FString Forward = W.Pure(TEXT("GetForwardVector"), MathLib, {{TEXT("InRot"), Yawed(W, W.Pure(TEXT("BreakRotator"), MathLib, {{TEXT("InRot"), W.Pure(TEXT("K2_GetActorRotation"), ActorClass, {})}}, TEXT("Yaw")))}});
  const FString Way = W.Pure(TEXT("Vector_Normal2D"), MathLib, {{TEXT("A"), W.Op(TEXT("Subtract_VectorVector"), To, Eye)}, {TEXT("Tolerance"), TEXT("0.0001")}});
  const FString Angle = W.Pure(TEXT("DegAcos"), MathLib, {{TEXT("A"), Clamp(W, W.Op(TEXT("Dot_VectorVector"), Forward, Way), TEXT("-1.0"), TEXT("1.0"))}});
  const FString Edge = W.Pure(TEXT("SelectFloat"), MathLib, {{TEXT("A"), W.Get(Vars::PeripheralFactor)}, {TEXT("B"), TEXT("0.0")}, {TEXT("bPickA"), W.Op(TEXT("LessEqual_DoubleDouble"), Angle, W.Get(Vars::Peripheral))}});
  const FString Cone = W.Pure(TEXT("SelectFloat"), MathLib, {{TEXT("A"), TEXT("1.0")}, {TEXT("B"), Edge}, {TEXT("bPickA"), W.Op(TEXT("LessEqual_DoubleDouble"), Angle, W.Get(Vars::Focus))}});
  W.Set(Vars::Seen, Mul(W, Range, Cone));
  // Crouched: a Character target that is crouching.
  const FString Cast = W.Id();
  const TSharedPtr<FJsonObject> CastStep = W.S.Node(Cast, TEXT("Cast"));
  CastStep->SetStringField(TEXT("targetClass"), TEXT("/Script/Engine.Character"));
  CastStep->SetBoolField(TEXT("pure"), true);
  W.S.Link(W.Get(Watched), FWriter::PinOf(Cast, TEXT("Object")));
  const FString AsCharacter = FWriter::PinOf(Cast, TEXT("AsCharacter"));
  Skip = W.If(W.Pure(TEXT("IsValid"), SystemLib, {{TEXT("Object"), AsCharacter}}));
  const FString Crouch = W.Id();
  W.S.Node(Crouch, TEXT("VariableGet"), TEXT("bIsCrouched"), TEXT("/Script/Engine.Character"));
  W.S.Link(AsCharacter, FWriter::PinOf(Crouch, TEXT("self")));
  const FString Upright = W.If(FWriter::PinOf(Crouch, TEXT("bIsCrouched")));
  W.Set(Vars::Seen, Mul(W, W.Get(Vars::Seen), W.Get(Vars::CrouchFactor)));
  W.Open.Append({Skip, Upright});
  // The line: anything a Visibility trace hits hides the target.
  Skip = W.If(W.Op(TEXT("Greater_DoubleDouble"), W.Get(Vars::Seen), TEXT("0.0")));
  const FString Hit = W.Call(TEXT("LineTraceSingle"), SystemLib, {{TEXT("Start"), Eye}, {TEXT("End"), To}, {TEXT("TraceChannel"), TEXT("TraceTypeQuery1")}, {TEXT("bIgnoreSelf"), TEXT("true")}});
  const FString Clear = W.If(FWriter::PinOf(Hit, TEXT("ReturnValue")));
  W.Set(Vars::Seen, TEXT("0.0"));
  W.Open.Add(Clear);
  const FString Unseen = W.If(W.Op(TEXT("Greater_DoubleDouble"), W.Get(Vars::Seen), TEXT("0.0")));
  W.Set(Vars::LastKnown, To);
  W.Open.Append({Skip, Unseen});
  W.Open.Add(Nobody);
  return W.S;
}

McpRecipeSteps::FSteps StepFunction() {
  using namespace McpRecipeSteps;
  FWriter W(TEXT("ss"), TEXT("$fss.then"));
  const FString Seen = TEXT("$fss.Seen");
  W.Set(TEXT("StealthWas"), W.Get(Vars::State));
  const FString Unseen = W.If(W.Op(TEXT("Greater_DoubleDouble"), Seen, TEXT("0.0")));
  W.Set(Vars::Alertness, W.Op(TEXT("FMin"), W.Get(Vars::AlertAt), Add(W, W.Get(Vars::Alertness), Mul(W, Mul(W, W.Get(Vars::Gain), Seen), Num(StepSeconds)))));
  W.Set(Vars::Unseen, TEXT("0"));
  const TArray<FString> Rose = W.Open;
  W.Open = {Unseen};
  W.Set(Vars::Unseen, W.Pure(TEXT("Min"), MathLib, {{TEXT("A"), W.Op(TEXT("Add_IntInt"), W.Get(Vars::Unseen), TEXT("1"))}, {TEXT("B"), TEXT("100000")}}));
  const FString Remember = W.If(W.Op(TEXT("Greater_IntInt"), W.Get(Vars::Unseen), W.Get(Vars::ForgetSteps)));
  W.Set(Vars::Alertness, W.Op(TEXT("FMax"), TEXT("0.0"), Sub(W, W.Get(Vars::Alertness), Mul(W, W.Get(Vars::Decay), Num(StepSeconds)))));
  W.Open.Add(Remember);
  W.Open.Append(Rose);

  const FString Below = W.If(W.Op(TEXT("GreaterEqual_DoubleDouble"), W.Get(Vars::Alertness), W.Get(Vars::AlertAt)));
  W.Set(Vars::State, TEXT("2"));
  const TArray<FString> Top = W.Open;
  W.Open = {Below};
  const FString Calm = W.If(W.Op(TEXT("BooleanOR"), IntEq(W, W.Get(Vars::State), TEXT("2")), IntEq(W, W.Get(Vars::State), TEXT("3"))));
  const FString Gone = W.If(W.Op(TEXT("BooleanOR"), W.Op(TEXT("NotEqual_IntInt"), W.Get(Vars::State), TEXT("2")), W.Op(TEXT("LessEqual_DoubleDouble"), W.Get(Vars::Alertness), W.Get(Vars::CalmAt))));
  W.Set(Vars::State, W.Pure(TEXT("SelectInt"), MathLib, {{TEXT("A"), TEXT("0")}, {TEXT("B"), TEXT("3")}, {TEXT("bPickA"), W.Op(TEXT("LessEqual_DoubleDouble"), W.Get(Vars::Alertness), TEXT("0.0"))}}));
  W.Open.Add(Gone); // still alerted
  const TArray<FString> After = W.Open;
  W.Open = {Calm};
  W.Set(Vars::State, W.Pure(TEXT("SelectInt"), MathLib, {{TEXT("A"), TEXT("1")}, {TEXT("B"), TEXT("0")}, {TEXT("bPickA"), W.Op(TEXT("GreaterEqual_DoubleDouble"), W.Get(Vars::Alertness), W.Get(Vars::SuspiciousAt))}}));
  W.Open.Append(Top);
  W.Open.Append(After);
  W.Set(Vars::Changed, W.Op(TEXT("NotEqual_IntInt"), W.Get(Vars::State), W.Get(TEXT("StealthWas"))));
  const FString Quiet = W.If(W.Get(Vars::Changed));
  const FString Told = W.Id();
  W.Do(W.S.Node(Told, TEXT("CallDelegate"), TEXT("OnStealthStateChanged")), Told, {{TEXT("State"), W.Get(Vars::State)}, {TEXT("Alertness"), W.Get(Vars::Alertness)}});
  W.Open.Add(Quiet);
  return W.S;
}

TArray<TSharedPtr<FJsonValue>> EventGraph() {
  using namespace McpRecipeSteps;
  FWriter W(TEXT("sg"), TEXT("$sbBegin.then"));
  W.Set(Vars::Base, Location(W));
  W.Set(Vars::BaseYaw, W.Pure(TEXT("BreakRotator"), MathLib, {{TEXT("InRot"), W.Pure(TEXT("K2_GetActorRotation"), ActorClass, {})}}, TEXT("Yaw")));
  const FString Timer = W.Call(TEXT("K2_SetTimerDelegate"), SystemLib, {{TEXT("Time"), Num(StepSeconds)}, {TEXT("bLooping"), TEXT("true")}});
  const TSharedPtr<FJsonObject> Tick = W.S.Node(TEXT("sgTick"), TEXT("CreateDelegate"), TEXT("K2_SetTimerDelegate"), SystemLib);
  Tick->SetStringField(TEXT("pinName"), TEXT("Delegate"));
  Tick->SetStringField(TEXT("eventName"), TEXT("StealthTick"));
  W.S.Link(TEXT("$sgTick.OutputDelegate"), FWriter::PinOf(Timer, TEXT("Delegate")));

  W.Open = {TEXT("$sgTick_event.then")};
  const FString Aware = W.If(IntEq(W, W.Get(Vars::State), TEXT("0")));
  W.Set(Vars::Time, Add(W, W.Get(Vars::Time), Num(StepSeconds)));
  W.Call(TEXT("StealthPose"), FString(), {});
  const TArray<FString> Patrolled = W.Open;
  W.Open = {Aware};
  W.Call(TEXT("K2_SetActorRotation"), ActorClass, {{TEXT("NewRotation"), Yawed(W, Atan2(W, Location(W), W.Get(Vars::LastKnown)))}, {TEXT("bTeleportPhysics"), TEXT("true")}});
  W.Open.Append(Patrolled);
  W.Call(TEXT("StealthSee"), FString(), {});
  W.Call(TEXT("StealthStep"), FString(), {{TEXT("Seen"), W.Get(Vars::Seen)}});
  return W.S.Out;
}

namespace {
TArray<TSharedPtr<FJsonValue>> Variables(const FSpec &S) {
  using namespace McpRecipeSteps;
  TArray<TSharedPtr<FJsonValue>> Out;
  for (const TPair<const TCHAR *, double> &Each : TArray<TPair<const TCHAR *, double>>{
           {Vars::EyeHeight, S.EyeHeight}, {Vars::Near, S.Near}, {Vars::Far, S.Far}, {Vars::Focus, S.Focus}, {Vars::Peripheral, S.Peripheral},
           {Vars::PeripheralFactor, S.PeripheralFactor}, {Vars::CrouchFactor, S.CrouchFactor}, {Vars::Gain, S.Gain}, {Vars::Decay, S.Decay},
           {Vars::SuspiciousAt, S.SuspiciousAt}, {Vars::AlertAt, S.AlertAt}, {Vars::CalmAt, S.CalmAt}, {Vars::Speed, S.Speed}, {Vars::Wait, S.Wait},
           {Vars::ScanAngle, S.ScanAngle}, {Vars::ScanPeriod, S.ScanPeriod}, {Vars::Phase, S.Phase}, {Vars::GroundOffset, S.GroundOffset}}) {
    Out.Add(Tunable(Each.Key, TEXT("Double"), Num(Each.Value)));
  }
  Out.Add(Tunable(Vars::ForgetSteps, TEXT("Int"), FString::FromInt(S.ForgetSteps())));
  Out.Add(Tunable(Vars::Target, TEXT("Object:/Script/Engine.Actor"), FString()));
  Out.Add(List<FVector>(Vars::Route, TEXT("Vector"), S.Route, Category, [](const FVector &P) -> TSharedPtr<FJsonValue> {
    const TSharedPtr<FJsonObject> V = MakeShared<FJsonObject>();
    V->SetNumberField(TEXT("x"), P.X);
    V->SetNumberField(TEXT("y"), P.Y);
    V->SetNumberField(TEXT("z"), P.Z);
    return MakeShared<FJsonValueObject>(V);
  }));
  for (const TCHAR *Name : {Vars::Time, Vars::Alertness, Vars::Seen, Vars::BaseYaw, Vars::Cycle, Vars::Into, Vars::Yaw}) {
    Out.Add(State(Name, TEXT("Double")));
  }
  for (const TCHAR *Name : {Vars::Unseen, Vars::State, TEXT("StealthWas")}) {
    Out.Add(State(Name, TEXT("Int")));
  }
  for (const TCHAR *Name : {Vars::Changed, Vars::Found}) {
    Out.Add(State(Name, TEXT("Bool")));
  }
  for (const TCHAR *Name : {Vars::LastKnown, Vars::Base, Vars::At}) {
    Out.Add(State(Name, TEXT("Vector")));
  }
  Out.Add(State(TEXT("StealthWatched"), TEXT("Object:/Script/Engine.Actor")));
  return Out;
}
} // namespace

TSharedPtr<FJsonObject> Recipe(const FSpec &Spec) {
  using namespace McpRecipeSteps;
  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
  Out->SetStringField(TEXT("description"), TEXT("Stealth guard: a patrol, a sight cone with range and posture, and alertness with states."));
  Out->SetStringField(TEXT("tag"), TEXT("StealthGuard"));
  Out->SetArrayField(TEXT("variables"), Variables(Spec));
  const TSharedPtr<FJsonObject> Changed = MakeShared<FJsonObject>();
  Changed->SetStringField(TEXT("name"), TEXT("OnStealthStateChanged"));
  Changed->SetArrayField(TEXT("parameters"), {Pin(TEXT("State"), TEXT("Int")), Pin(TEXT("Alertness"), TEXT("Double"))});
  Out->SetArrayField(TEXT("dispatchers"), {MakeShared<FJsonValueObject>(Changed)});
  Out->SetArrayField(TEXT("functions"), {Function(TEXT("fsp"), TEXT("StealthPose"), {}, {}, false, PoseFunction()),
                                         Function(TEXT("fsv"), TEXT("StealthSee"), {}, {}, false, SeeFunction()),
                                         Function(TEXT("fss"), TEXT("StealthStep"), {Pin(TEXT("Seen"), TEXT("Double"))}, {}, false, StepFunction())});
  const TSharedPtr<FJsonObject> Hook = MakeShared<FJsonObject>();
  Hook->SetStringField(TEXT("id"), TEXT("sbBegin"));
  Hook->SetStringField(TEXT("event"), TEXT("BeginPlay"));
  Out->SetArrayField(TEXT("hooks"), {MakeShared<FJsonValueObject>(Hook)});
  Out->SetArrayField(TEXT("eventGraph"), EventGraph());
  return Out;
}
} // namespace McpStealth
