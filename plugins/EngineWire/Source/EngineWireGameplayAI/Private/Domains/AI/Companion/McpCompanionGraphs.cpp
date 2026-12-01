// Copyright (c) 2025 EngineWire Contributors
// The companion's functions in plain nodes, each the model's (McpCompanionModel.cpp) operation for operation:
//   CompanionSlot(LeaderAt, LeaderYaw) -> Slot: the slot beside a leader there (pure).
//   CompanionSeen(Point, Eye, Forward): whether the camera at Eye looking along Forward sees Point (its cone and reach,
//   then a Visibility trace), into CompanionInSight.
//   CompanionDecide(Here, LeaderAt, LeaderYaw, LeaderSpeed, SeenHere, SeenSlot, Wander): the step's mode, goal and
//   speed (teleport, yield, wander, or walk, run and settle about the slot).
#include "Domains/AI/Companion/McpCompanion.h"
#include "Domains/AI/Companion/McpCompanionVars.h"

namespace McpCompanion {
namespace {
FString D(McpRecipeSteps::FWriter &W, const TCHAR *Fn, const FString &A, const FString &B) { return W.Op(Fn, A, B); }
FString And(McpRecipeSteps::FWriter &W, const FString &A, const FString &B) { return W.Op(TEXT("BooleanAND"), A, B); }
FString Not(McpRecipeSteps::FWriter &W, const FString &A) { return W.Pure(TEXT("Not_PreBool"), McpRecipeSteps::MathLib, {{TEXT("A"), A}}); }
FString Vec(McpRecipeSteps::FWriter &W, const FString &X, const FString &Y, const FString &Z) { return W.Pure(TEXT("MakeVector"), McpRecipeSteps::MathLib, {{TEXT("X"), X}, {TEXT("Y"), Y}, {TEXT("Z"), Z}}); }
FString Sin(McpRecipeSteps::FWriter &W, const FString &Yaw) { return W.Pure(TEXT("DegSin"), McpRecipeSteps::MathLib, {{TEXT("A"), Yaw}}); }
FString Cos(McpRecipeSteps::FWriter &W, const FString &Yaw) { return W.Pure(TEXT("DegCos"), McpRecipeSteps::MathLib, {{TEXT("A"), Yaw}}); }
FString Ahead(McpRecipeSteps::FWriter &W, const FString &Yaw) { return Vec(W, Cos(W, Yaw), Sin(W, Yaw), TEXT("0.0")); }
FString Beside(McpRecipeSteps::FWriter &W, const FString &Yaw) { return Vec(W, D(W, TEXT("Subtract_DoubleDouble"), TEXT("0.0"), Sin(W, Yaw)), Cos(W, Yaw), TEXT("0.0")); }
FString Scale(McpRecipeSteps::FWriter &W, const FString &V, const FString &S) { return W.Pure(TEXT("Multiply_VectorFloat"), McpRecipeSteps::MathLib, {{TEXT("A"), V}, {TEXT("B"), S}}); }
FString Flat(McpRecipeSteps::FWriter &W, const FString &V) { return W.Pure(TEXT("VSizeXY"), McpRecipeSteps::MathLib, {{TEXT("A"), V}}); }
FString Pick(McpRecipeSteps::FWriter &W, const TCHAR *Fn, const FString &A, const FString &B, const FString &When) {
  return W.Pure(Fn, McpRecipeSteps::MathLib, {{TEXT("A"), A}, {TEXT("B"), B}, {TEXT("bPickA"), When}});
}
} // namespace

McpRecipeSteps::FSteps SlotFunction() {
  McpRecipeSteps::FWriter W(TEXT("cl"), TEXT("$fcl.then"));
  const FString Yaw = TEXT("$fcl.LeaderYaw");
  const FString Offset = W.Op(TEXT("Add_VectorVector"), Scale(W, Ahead(W, Yaw), W.Get(Vars::Forward)), Scale(W, Beside(W, Yaw), W.Get(Vars::Right)));
  W.S.Link(W.Op(TEXT("Add_VectorVector"), TEXT("$fcl.LeaderAt"), Offset), TEXT("$fcl_return.Slot"));
  return W.S;
}

McpRecipeSteps::FSteps SeenFunction() {
  using namespace McpRecipeSteps;
  FWriter W(TEXT("cs"), TEXT("$fcs.then"));
  const FString Point = TEXT("$fcs.Point"), Eye = TEXT("$fcs.Eye");
  W.Set(Vars::Seen, TEXT("false"));
  const FString Way = W.Pure(TEXT("Normal"), MathLib, {{TEXT("A"), W.Op(TEXT("Subtract_VectorVector"), Point, Eye)}, {TEXT("Tolerance"), TEXT("0.0001")}});
  const FString Cosine = W.Pure(TEXT("FClamp"), MathLib, {{TEXT("Value"), W.Op(TEXT("Dot_VectorVector"), TEXT("$fcs.Forward"), Way)}, {TEXT("Min"), TEXT("-1.0")}, {TEXT("Max"), TEXT("1.0")}});
  const FString Angle = W.Pure(TEXT("DegAcos"), MathLib, {{TEXT("A"), Cosine}});
  const FString Reach = W.Pure(TEXT("Vector_Distance"), MathLib, {{TEXT("V1"), Eye}, {TEXT("V2"), Point}});
  W.If(And(W, D(W, TEXT("LessEqual_DoubleDouble"), Angle, D(W, TEXT("Multiply_DoubleDouble"), W.Get(Vars::ViewAngle), TEXT("0.5"))),
           D(W, TEXT("LessEqual_DoubleDouble"), Reach, W.Get(Vars::SightRange))));
  const FString Hit = W.Call(TEXT("LineTraceSingle"), SystemLib, {{TEXT("Start"), Eye}, {TEXT("End"), Point}, {TEXT("TraceChannel"), TEXT("TraceTypeQuery1")}, {TEXT("bIgnoreSelf"), TEXT("true")}});
  W.If(Not(W, FWriter::PinOf(Hit, TEXT("ReturnValue"))));
  W.Set(Vars::Seen, TEXT("true"));
  return W.S;
}

McpRecipeSteps::FSteps DecideFunction() {
  using namespace McpRecipeSteps;
  FWriter W(TEXT("cd"), TEXT("$fcd.then"));
  const FString Here = TEXT("$fcd.Here"), Leader = TEXT("$fcd.LeaderAt"), Yaw = TEXT("$fcd.LeaderYaw"), Pace = TEXT("$fcd.LeaderSpeed");
  const TCHAR *Was = TEXT("CompanionWas");
  W.Set(Vars::Teleported, TEXT("false"));
  W.Set(Was, W.Get(Vars::Mode));
  W.Set(Vars::Still, Pick(W, TEXT("SelectFloat"), D(W, TEXT("Add_DoubleDouble"), W.Get(Vars::Still), Num(StepSeconds)), TEXT("0.0"),
                         D(W, TEXT("Less_DoubleDouble"), Pace, Num(StillSpeed))));
  const auto At = [&] { return W.Pure(TEXT("CompanionSlot"), FString(), {{TEXT("LeaderAt"), Leader}, {TEXT("LeaderYaw"), Yaw}}, TEXT("Slot")); };
  const FString Rel = W.Op(TEXT("Subtract_VectorVector"), Here, Leader);
  const FString Front = W.Op(TEXT("Dot_VectorVector"), Rel, Ahead(W, Yaw));
  const FString Side = W.Op(TEXT("Dot_VectorVector"), Rel, Beside(W, Yaw));
  const FString Unseen = And(W, Not(W, TEXT("$fcd.SeenHere")), Not(W, TEXT("$fcd.SeenSlot")));
  const FString NoTeleport = W.If(And(W, D(W, TEXT("Greater_DoubleDouble"), Flat(W, Rel), W.Get(Vars::Leash)), Unseen));
  W.Set(Vars::Mode, TEXT("4"));
  W.Set(Vars::Goal, At());
  W.Set(Vars::Teleported, TEXT("true"));
  W.Set(Vars::WanderClock, TEXT("0.0"));
  W.Set(Vars::Speed, W.Get(Vars::Run));
  TArray<FString> Done = W.Open;

  W.Open = {NoTeleport};
  const FString Moving = And(W, D(W, TEXT("GreaterEqual_DoubleDouble"), Pace, Num(StillSpeed)), D(W, TEXT("Greater_DoubleDouble"), Front, TEXT("0.0")));
  const FString Inside = And(W, D(W, TEXT("Less_DoubleDouble"), Front, D(W, TEXT("Add_DoubleDouble"), Pace, W.Get(Vars::Clearance))),
                             D(W, TEXT("Less_DoubleDouble"), W.Pure(TEXT("Abs"), MathLib, {{TEXT("A"), Side}}), W.Get(Vars::Clearance)));
  const FString NoYield = W.If(And(W, Moving, Inside));
  W.Set(Vars::Mode, TEXT("5"));
  const FString Twice = D(W, TEXT("Multiply_DoubleDouble"), W.Get(Vars::Clearance), TEXT("2.0"));
  const FString Away = Pick(W, TEXT("SelectFloat"), Twice, D(W, TEXT("Subtract_DoubleDouble"), TEXT("0.0"), D(W, TEXT("Multiply_DoubleDouble"), W.Get(Vars::Clearance), TEXT("2.0"))),
                            D(W, TEXT("GreaterEqual_DoubleDouble"), Side, TEXT("0.0")));
  W.Set(Vars::Goal, W.Op(TEXT("Add_VectorVector"), Here, Scale(W, Beside(W, Yaw), Away)));
  W.Set(Vars::WanderClock, TEXT("0.0"));
  W.Set(Vars::Speed, W.Get(Vars::Run));
  Done.Append(W.Open);

  W.Open = {NoYield};
  const FString Idle = And(W, D(W, TEXT("GreaterEqual_DoubleDouble"), W.Get(Vars::Still), W.Get(Vars::IdleAfter)),
                          D(W, TEXT("Greater_DoubleDouble"), W.Get(Vars::WanderRadius), TEXT("0.0")));
  const FString Near = D(W, TEXT("LessEqual_DoubleDouble"), Flat(W, W.Op(TEXT("Subtract_VectorVector"), Here, At())), W.Get(Vars::RunAt));
  const FString NoWander = W.If(And(W, Idle, Near));
  W.Set(Vars::Mode, TEXT("3"));
  W.Set(Vars::WanderClock, D(W, TEXT("Subtract_DoubleDouble"), W.Get(Vars::WanderClock), Num(StepSeconds)));
  const FString Keep = W.If(D(W, TEXT("LessEqual_DoubleDouble"), W.Get(Vars::WanderClock), TEXT("0.0")));
  W.Set(Vars::Goal, TEXT("$fcd.Wander"));
  W.Set(Vars::WanderClock, W.Get(Vars::WanderSeconds));
  W.Open.Add(Keep);
  W.Set(Vars::Speed, W.Get(Vars::Walk));
  Done.Append(W.Open);

  W.Open = {NoWander};
  W.Set(Vars::WanderClock, TEXT("0.0"));
  W.Set(Vars::Goal, At());
  const FString Gap = Flat(W, W.Op(TEXT("Subtract_VectorVector"), Here, At()));
  const FString Hold = Pick(W, TEXT("SelectFloat"), D(W, TEXT("Multiply_DoubleDouble"), W.Get(Vars::Arrive), TEXT("2.0")), W.Get(Vars::Arrive),
                            W.Op(TEXT("EqualEqual_IntInt"), W.Get(Was), TEXT("0")));
  const FString Going = Pick(W, TEXT("SelectInt"), TEXT("2"), TEXT("1"), D(W, TEXT("Greater_DoubleDouble"), Gap, W.Get(Vars::RunAt)));
  W.Set(Vars::Mode, Pick(W, TEXT("SelectInt"), TEXT("0"), Going, D(W, TEXT("LessEqual_DoubleDouble"), Gap, Hold)));
  W.Set(Vars::Speed, Pick(W, TEXT("SelectFloat"), W.Get(Vars::Run), W.Get(Vars::Walk), W.Op(TEXT("EqualEqual_IntInt"), W.Get(Vars::Mode), TEXT("2"))));
  W.Open.Append(Done);
  W.Set(Vars::Changed, W.Op(TEXT("NotEqual_IntInt"), W.Get(Vars::Mode), W.Get(Was)));
  return W.S;
}
} // namespace McpCompanion
