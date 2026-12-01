// Copyright (c) 2025 EngineWire Contributors
// The guard's graphs in plain nodes, each the model's function (McpStealthModel.cpp) operation for operation:
//   StealthPose: the patrol (or the scan of a standing guard) at StealthTime, set on the actor.
//   StealthSee: the target's sight into StealthSeen (range, cone, posture, a Visibility trace, then the light it is in),
//   and where it was seen into StealthLastKnown.
//   StealthStep(Seen, Heard, For): alertness and state (Heard standing for For seconds of sound); OnStealthStateChanged(State, Alertness) when the state changes.
// The event graph: BeginPlay keeps where the guard was placed, gathers the level's lights and starts a 0.1 s looping
// timer on StealthTick: an unaware guard's patrol clock runs and it is posed, any other stands and faces the last place
// it saw or heard the target; once a second it gathers the lights again; then it looks, listens, and steps. The senses'
// functions are in McpStealthSenseGraphs.cpp, the variables and the recipe in McpStealthRecipe.cpp.
#include "Domains/AI/Stealth/McpStealthGraphs.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

namespace McpStealth::Graph {


FSteps PoseFunction() {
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

FSteps SeeFunction() {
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
  W.Set(Vars::BodyHalf, TEXT("0.0"));
  Skip = W.If(W.Pure(TEXT("IsValid"), SystemLib, {{TEXT("Object"), AsCharacter}}));
  // Its body, for the light on it: the capsule's half height.
  W.Set(Vars::BodyHalf, W.Pure(TEXT("GetScaledCapsuleHalfHeight"), TEXT("/Script/Engine.CapsuleComponent"), {{TEXT("self"), Member(W, AsCharacter, TEXT("CapsuleComponent"), TEXT("/Script/Engine.Character"))}}));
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
  const TArray<FString> Hidden = W.Open;
  // In the clear: times the light on the target's body.
  W.Open = {Clear};
  const FString Lightless = W.If(W.Get(Vars::LightAware));
  W.Call(TEXT("StealthBodyLight"), FString(), {{TEXT("At"), To}, {TEXT("HalfHeight"), W.Get(Vars::BodyHalf)}});
  W.Set(Vars::Seen, Mul(W, W.Get(Vars::Seen), W.Get(Vars::Lit)));
  W.Open.Append(Hidden);
  W.Open.Add(Lightless);
  const FString Unseen = W.If(W.Op(TEXT("Greater_DoubleDouble"), W.Get(Vars::Seen), TEXT("0.0")));
  W.Set(Vars::LastKnown, To);
  W.Open.Append({Skip, Unseen});
  W.Open.Add(Nobody);
  return W.S;
}

FSteps StepFunction() {
  FWriter W(TEXT("ss"), TEXT("$fss.then"));
  const FString Seen = TEXT("$fss.Seen");
  W.Set(TEXT("StealthWas"), W.Get(Vars::State));
  const FString Heard = TEXT("$fss.Heard");
  const FString Unseen = W.If(Or(W, W.Op(TEXT("Greater_DoubleDouble"), Seen, TEXT("0.0")), W.Op(TEXT("Greater_DoubleDouble"), Heard, TEXT("0.0"))));
  const FString Unlooked = W.If(W.Op(TEXT("Greater_DoubleDouble"), Seen, TEXT("0.0")));
  W.Set(Vars::Alertness, W.Op(TEXT("FMin"), W.Get(Vars::AlertAt), Add(W, W.Get(Vars::Alertness), Mul(W, Mul(W, W.Get(Vars::Gain), Seen), Num(StepSeconds)))));
  W.Open.Add(Unlooked);
  // Sound raises it too, but never past the cap.
  const FString Unheard = W.If(And(W, W.Op(TEXT("Greater_DoubleDouble"), Heard, TEXT("0.0")), W.Op(TEXT("Less_DoubleDouble"), W.Get(Vars::Alertness), W.Get(Vars::HearCap))));
  W.Set(Vars::Alertness, W.Op(TEXT("FMin"), W.Get(Vars::HearCap), Add(W, W.Get(Vars::Alertness), Mul(W, Mul(W, W.Get(Vars::HearGain), Heard), TEXT("$fss.For")))));
  W.Open.Add(Unheard);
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
  FWriter W(TEXT("sg"), TEXT("$sbBegin.then"));
  W.Set(Vars::Base, Location(W));
  W.Set(Vars::BaseYaw, W.Pure(TEXT("BreakRotator"), MathLib, {{TEXT("InRot"), W.Pure(TEXT("K2_GetActorRotation"), ActorClass, {})}}, TEXT("Yaw")));
  W.Call(TEXT("StealthGatherLights"), FString(), {});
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
  // The lights again once a second (ten ticks), for lights turned on, off or moved.
  W.Set(Vars::LightsAge, W.Op(TEXT("Add_IntInt"), W.Get(Vars::LightsAge), TEXT("1")));
  const FString Fresh = W.If(W.Op(TEXT("GreaterEqual_IntInt"), W.Get(Vars::LightsAge), TEXT("10")));
  W.Call(TEXT("StealthGatherLights"), FString(), {});
  W.Set(Vars::LightsAge, TEXT("0"));
  W.Open.Add(Fresh);
  W.Call(TEXT("StealthSee"), FString(), {});
  W.Call(TEXT("StealthHearing"), FString(), {});
  W.Call(TEXT("StealthStep"), FString(), {{TEXT("Seen"), W.Get(Vars::Seen)}, {TEXT("Heard"), W.Get(Vars::Heard)}, {TEXT("For"), W.Get(Vars::HeardFor)}});
  return W.S.Out;
}
} // namespace McpStealth::Graph
