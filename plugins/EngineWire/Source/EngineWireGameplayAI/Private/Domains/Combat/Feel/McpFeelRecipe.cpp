// Copyright (c) 2025 EngineWire Contributors
// The combat feel as a behaviour recipe (McpBlueprintBehaviour::Author), with plain engine nodes only:
//   FeelInArc(Target, Move) -> In: Target's body lies within the move's height and range, its centre in the horizontal arc in front.
//   FeelStart(To): the move begins at its first frame; the buffer is spent and the swing has hit nothing yet.
//   FeelUnfreeze: the pawn and every target the hit pause slowed run at full speed again.
//   FeelStrike: every target in the arc the swing has not hit yet (with a team variable, not one of the pawn's side) is hit: ApplyDamage, a launch for a Character,
//     OnCombatHit; then the pause (hitstop frames, the pawn and those hit slowed) and camera trauma.
// CombatStep and the event graph that runs it are in McpFeelStep.cpp and McpFeelGraph.cpp.
#include "Domains/Combat/Feel/McpFeel.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/Combat/Feel/McpFeelVars.h"
#include "Domains/Combat/Feel/McpFeelWriter.h"

namespace McpFeel {
namespace {
const FString Category = TEXT("Combat Feel");
const FString ActorType = TEXT("Object:/Script/Engine.Actor");

template <typename T> TArray<T> Column(const FSpec &Spec, TFunctionRef<T(const FMove &)> Of) {
  TArray<T> Out;
  for (const FMove &M : Spec.Moves) {
    Out.Add(Of(M));
  }
  return Out;
}

TArray<TSharedPtr<FJsonValue>> Variables(const FSpec &Spec) {
  using namespace McpRecipeSteps;
  TArray<int32> Chain;
  for (const FMove &M : Spec.Moves) {
    Chain.Append(M.Chain);
  }
  auto Int = [&Spec](TFunctionRef<int32(const FMove &)> Of) { return Column<int32>(Spec, Of); };
  auto Real = [&Spec](TFunctionRef<double(const FMove &)> Of) { return Column<double>(Spec, Of); };
  TArray<TSharedPtr<FJsonValue>> Out = {
      Strings(Vars::Names, Column<FString>(Spec, [](const FMove &M) { return M.Name; }), Category), Strings(Vars::Keys, Spec.Keys, Category), Ints(Vars::Starts, Spec.Starts, Category),
      Ints(Vars::Chain, Chain, Category), Ints(Vars::Startup, Int([](const FMove &M) { return M.Startup; }), Category), Ints(Vars::Active, Int([](const FMove &M) { return M.Active; }), Category),
      Ints(Vars::Recovery, Int([](const FMove &M) { return M.Recovery; }), Category), Ints(Vars::CancelFrom, Int([](const FMove &M) { return M.CancelFrom; }), Category),
      Ints(Vars::CancelTo, Int([](const FMove &M) { return M.CancelTo; }), Category), Ints(Vars::Hitstop, Int([](const FMove &M) { return M.Hitstop; }), Category),
      Reals(Vars::Damage, Real([](const FMove &M) { return M.Damage; }), Category), Reals(Vars::Range, Real([](const FMove &M) { return M.Range; }), Category),
      Reals(Vars::Arc, Real([](const FMove &M) { return M.Arc; }), Category), Reals(Vars::Height, Real([](const FMove &M) { return M.Height; }), Category),
      Reals(Vars::Knock, Real([](const FMove &M) { return M.Knock; }), Category), Reals(Vars::Lift, Real([](const FMove &M) { return M.Lift; }), Category),
      Reals(Vars::Shake, Real([](const FMove &M) { return M.Shake; }), Category),
      Variable(Vars::Buffer, TEXT("Int"), FString::FromInt(Spec.Buffer), true, Category),
      Variable(Vars::ShakeAngle, TEXT("Double"), FString::SanitizeFloat(Spec.ShakeAngle), true, Category),
      Variable(Vars::ShakeDecay, TEXT("Double"), FString::SanitizeFloat(Spec.ShakeDecay), true, Category),
      Variable(Vars::FreezeDilation, TEXT("Double"), FString::SanitizeFloat(Spec.FreezeDilation), true, Category),
      Variable(Vars::TargetClass, TEXT("Class:/Script/Engine.Pawn"), Spec.TargetClass, true, Category),
      // Which variable the graph compares is fixed when it is written: this records it for the audit, not to edit.
      Variable(Vars::TeamVariable, TEXT("String"), Spec.TeamVariable, false, Category)};
  // Written when empty too: a moveset compiled again without a team drops the one an earlier compile recorded.
  Out.Last()->AsObject()->SetStringField(TEXT("defaultValue"), Spec.TeamVariable);
  for (const TCHAR *Name : {Vars::Move, Vars::Buffered, Vars::Pending}) {
    Out.Add(Variable(Name, TEXT("Int"), TEXT("-1"), false, Category));
  }
  for (const TCHAR *Name : {Vars::Frame, Vars::BufferAge, Vars::Freeze, Vars::Hits}) {
    Out.Add(Variable(Name, TEXT("Int"), FString(), false, Category));
  }
  for (const TCHAR *Name : {Vars::Trauma, Vars::ShakePitch, Vars::ShakeYaw, Vars::ShakeRoll}) {
    Out.Add(Variable(Name, TEXT("Double"), FString(), false, Category));
  }
  for (const TCHAR *Name : {Vars::HitThisSwing, Vars::Frozen, Vars::NewHits}) {
    Out.Add(Variable(Name, TEXT("Array:") + ActorType, FString(), false, Category));
  }
  return Out;
}

McpRecipeSteps::FSteps InArcSteps() {
  using namespace McpRecipeSteps;
  FWriter W(TEXT("ia"), TEXT("$fia.then"));
  const FString Move = TEXT("$fia.Move");
  // The target's body: its root component's bounds (Get Component Bounds), as the model's CentreOf and BodyOf. The arc
  // faces the body's centre, and range and height reach the body's box extent.
  const FString Root = W.Pure(TEXT("K2_GetRootComponent"), ActorClass, {{TEXT("self"), TEXT("$fia.Target")}});
  const FString Offset = W.Op(TEXT("Subtract_VectorVector"), W.Pure(TEXT("GetComponentBounds"), SystemLib, {{TEXT("Component"), Root}}, TEXT("Origin")),
                              W.Pure(TEXT("K2_GetActorLocation"), ActorClass, {}));
  const FString Forward = W.Pure(TEXT("Conv_VectorToVector2D"), MathLib, {{TEXT("InVector"), W.Pure(TEXT("GetActorForwardVector"), ActorClass, {})}});
  const FString Flat = W.Pure(TEXT("Conv_VectorToVector2D"), MathLib, {{TEXT("InVector"), Offset}});
  const FString Distance = W.Pure(TEXT("VSizeXY"), MathLib, {{TEXT("A"), Offset}});
  const FString Cos = W.Pure(TEXT("DegCos"), MathLib, {{TEXT("A"), W.Op(TEXT("Divide_DoubleDouble"), W.At(Vars::Arc, Move), TEXT("2.0"))}});
  const FString Need = W.Op(TEXT("Multiply_DoubleDouble"), W.Op(TEXT("Multiply_DoubleDouble"), Cos, Distance), W.Pure(TEXT("VSize2D"), MathLib, {{TEXT("A"), Forward}}));
  const FString Facing = W.Op(TEXT("GreaterEqual_DoubleDouble"), W.Pure(TEXT("DotProduct2D"), MathLib, {{TEXT("A"), Forward}, {TEXT("B"), Flat}}), Need);
  const FString Body = W.Pure(TEXT("GetComponentBounds"), SystemLib, {{TEXT("Component"), Root}}, TEXT("BoxExtent"));
  const FString Side = W.Pure(TEXT("FMin"), MathLib, {{TEXT("A"), W.Pure(TEXT("BreakVector"), MathLib, {{TEXT("InVec"), Body}}, TEXT("X"))},
                                                      {TEXT("B"), W.Pure(TEXT("BreakVector"), MathLib, {{TEXT("InVec"), Body}}, TEXT("Y"))}});
  const FString Near = W.Op(TEXT("LessEqual_DoubleDouble"), W.Op(TEXT("Subtract_DoubleDouble"), Distance, Side), W.At(Vars::Range, Move));
  const FString Rise = W.Op(TEXT("Subtract_DoubleDouble"), W.Pure(TEXT("Abs"), MathLib, {{TEXT("A"), W.Pure(TEXT("BreakVector"), MathLib, {{TEXT("InVec"), Offset}}, TEXT("Z"))}}),
                            W.Pure(TEXT("BreakVector"), MathLib, {{TEXT("InVec"), Body}}, TEXT("Z")));
  const FString Level = W.Op(TEXT("LessEqual_DoubleDouble"), Rise, W.At(Vars::Height, Move));
  W.S.Link(W.Op(TEXT("BooleanAND"), W.Op(TEXT("BooleanAND"), Facing, Near), Level), TEXT("$fia_return.In"));
  return W.S;
}

McpRecipeSteps::FSteps StartSteps() {
  using namespace McpRecipeSteps;
  FWriter W(TEXT("st"), TEXT("$fst.then"));
  W.Set(Vars::Move, TEXT("$fst.To"));
  W.Set(Vars::Frame, TEXT("0"));
  W.Set(Vars::Buffered, TEXT("-1"));
  W.Call(TEXT("Array_Clear"), ArrayLib, {{TEXT("TargetArray"), W.Get(Vars::HitThisSwing)}});
  return W.S;
}

McpRecipeSteps::FSteps UnfreezeSteps() {
  using namespace McpRecipeSteps;
  FWriter W(TEXT("uf"), TEXT("$fuf.then"));
  W.Set(TEXT("CustomTimeDilation"), TEXT("1.0"));
  W.ForEach(W.Get(Vars::Frozen), [&W](const FString &Each) {
    const FString Skip = W.If(W.Pure(TEXT("IsValid"), SystemLib, {{TEXT("Object"), Each}}));
    W.Set(TEXT("CustomTimeDilation"), TEXT("1.0"), ActorClass, Each);
    W.Open.Add(Skip);
  });
  W.Call(TEXT("Array_Clear"), ArrayLib, {{TEXT("TargetArray"), W.Get(Vars::Frozen)}});
  return W.S;
}

McpRecipeSteps::FSteps StrikeSteps(const FSpec &Spec, const FString &SideCast, const FString &TeamFn, const FString &TeamLib) {
  using namespace McpRecipeSteps;
  FWriter W(TEXT("sk"), TEXT("$fsk.then"));
  const FString Move = W.Get(Vars::Move);
  W.Call(TEXT("Array_Clear"), ArrayLib, {{TEXT("TargetArray"), W.Get(Vars::NewHits)}});
  const FString All = W.Call(TEXT("GetAllActorsOfClass"), StaticsLib, {{TEXT("ActorClass"), W.Get(Vars::TargetClass)}});
  W.ForEach(FWriter::PinOf(All, TEXT("OutActors")), [&](const FString &Each) {
    const FString Other = W.Op(TEXT("NotEqual_ObjectObject"), Each, W.Self());
    const FString Fresh = W.Pure(TEXT("Not_PreBool"), MathLib, {{TEXT("A"), W.Pure(TEXT("Array_Contains"), ArrayLib, {{TEXT("TargetArray"), W.Get(Vars::HitThisSwing)}, {TEXT("ItemToFind"), Each}})}});
    const FString In = W.Pure(TEXT("FeelInArc"), FString(), {{TEXT("Target"), Each}, {TEXT("Move"), Move}}, TEXT("In"));
    const FString Skip = W.If(W.Op(TEXT("BooleanAND"), W.Op(TEXT("BooleanAND"), Other, Fresh), In));
    FString Ally, NoSide;
    if (!Spec.TeamVariable.IsEmpty()) {
      // A target of the team class is struck only when its value differs from the pawn's; any other has no side.
      const FString AsSide = W.Id();
      W.S.Node(AsSide, TEXT("Cast"))->SetStringField(TEXT("targetClass"), Spec.TeamClass);
      W.S.Link(Each, FWriter::PinOf(AsSide, TEXT("Object")));
      W.Join(AsSide);
      W.Open = {FWriter::PinOf(AsSide, TEXT("then"))};
      NoSide = FWriter::PinOf(AsSide, TEXT("CastFailed"));
      const FString Theirs = W.Id();
      W.S.Node(Theirs, TEXT("VariableGet"), Spec.TeamVariable, Spec.TeamClass);
      W.S.Link(FWriter::PinOf(AsSide, SideCast), FWriter::PinOf(Theirs, TEXT("self")));
      Ally = W.If(W.Pure(TeamFn, TeamLib, {{TEXT("A"), W.Get(Spec.TeamVariable)}, {TEXT("B"), FWriter::PinOf(Theirs, Spec.TeamVariable)}}));
      W.Open.Add(NoSide);
    }
    W.Call(TEXT("Array_Add"), ArrayLib, {{TEXT("TargetArray"), W.Get(Vars::HitThisSwing)}, {TEXT("NewItem"), Each}});
    W.Call(TEXT("Array_Add"), ArrayLib, {{TEXT("TargetArray"), W.Get(Vars::NewHits)}, {TEXT("NewItem"), Each}});
    W.Call(TEXT("ApplyDamage"), StaticsLib, {{TEXT("DamagedActor"), Each}, {TEXT("BaseDamage"), W.At(Vars::Damage, Move)},
                                              {TEXT("EventInstigator"), W.Pure(TEXT("GetController"), TEXT("/Script/Engine.Pawn"), {})},
                                              {TEXT("DamageCauser"), W.Self()}});
    const FString Hit = W.Id();
    W.Do(W.S.Node(Hit, TEXT("CallDelegate"), TEXT("OnCombatHit")), Hit, {{TEXT("Victim"), Each}, {TEXT("Move"), Move}});
    // A Character is launched away from the pawn and up.
    const FString AsCharacter = W.Id();
    const TSharedPtr<FJsonObject> Cast = W.S.Node(AsCharacter, TEXT("Cast"));
    Cast->SetStringField(TEXT("targetClass"), TEXT("/Script/Engine.Character"));
    W.S.Link(Each, FWriter::PinOf(AsCharacter, TEXT("Object")));
    W.Join(AsCharacter);
    W.Open = {FWriter::PinOf(AsCharacter, TEXT("then"))};
    const FString Failed = FWriter::PinOf(AsCharacter, TEXT("CastFailed"));
    const FString Offset = W.Op(TEXT("Subtract_VectorVector"), W.Pure(TEXT("K2_GetActorLocation"), ActorClass, {{TEXT("self"), Each}}),
                                W.Pure(TEXT("K2_GetActorLocation"), ActorClass, {}));
    const FString Flat = W.Pure(TEXT("MakeVector"), MathLib, {{TEXT("X"), W.Pure(TEXT("BreakVector"), MathLib, {{TEXT("InVec"), Offset}}, TEXT("X"))},
                                                              {TEXT("Y"), W.Pure(TEXT("BreakVector"), MathLib, {{TEXT("InVec"), Offset}}, TEXT("Y"))}, {TEXT("Z"), TEXT("0.0")}});
    const FString Away = W.Pure(TEXT("Multiply_VectorFloat"), MathLib, {{TEXT("A"), W.Pure(TEXT("Normal"), MathLib, {{TEXT("A"), Flat}})}, {TEXT("B"), W.At(Vars::Knock, Move)}});
    const FString Up = W.Pure(TEXT("MakeVector"), MathLib, {{TEXT("X"), TEXT("0.0")}, {TEXT("Y"), TEXT("0.0")}, {TEXT("Z"), W.At(Vars::Lift, Move)}});
    // Scaled down by how much heavier the target is than the pawn (CharacterMovement Mass): a boss is staggered, not thrown.
    // Their mass is only kept off zero (UE_SMALL_NUMBER, the least CharacterMovement divides an impulse by), so a target no
    // heavier than the pawn is launched in full whatever the two weigh, both under 1 included.
    const auto Mass = [&W](const FString &Of) {
      const FString Move = W.Id(), Weight = W.Id();
      W.S.Node(Move, TEXT("VariableGet"), TEXT("CharacterMovement"), TEXT("/Script/Engine.Character"));
      if (!Of.IsEmpty()) {
        W.S.Link(Of, FWriter::PinOf(Move, TEXT("self")));
      }
      W.S.Node(Weight, TEXT("VariableGet"), TEXT("Mass"), TEXT("/Script/Engine.CharacterMovementComponent"));
      W.S.Link(FWriter::PinOf(Move, TEXT("CharacterMovement")), FWriter::PinOf(Weight, TEXT("self")));
      return FWriter::PinOf(Weight, TEXT("Mass"));
    };
    const FString Theirs = W.Pure(TEXT("FMax"), MathLib, {{TEXT("A"), Mass(FWriter::PinOf(AsCharacter, TEXT("AsCharacter")))}, {TEXT("B"), TEXT("1e-8")}});
    const FString Scale = W.Pure(TEXT("FMin"), MathLib, {{TEXT("A"), W.Op(TEXT("Divide_DoubleDouble"), Mass(FString()), Theirs)}, {TEXT("B"), TEXT("1.0")}});
    W.Call(TEXT("LaunchCharacter"), TEXT("/Script/Engine.Character"), {{TEXT("self"), FWriter::PinOf(AsCharacter, TEXT("AsCharacter"))},
                                                                     {TEXT("LaunchVelocity"), W.Pure(TEXT("Multiply_VectorFloat"), MathLib, {{TEXT("A"), W.Op(TEXT("Add_VectorVector"), Away, Up)}, {TEXT("B"), Scale}})},
                                                                     {TEXT("bXYOverride"), TEXT("true")}, {TEXT("bZOverride"), TEXT("true")}});
    W.Open.Append({Failed, Skip});
    if (!Ally.IsEmpty()) {
      W.Open.Add(Ally);
    }
  });
  const FString Count = W.Pure(TEXT("Array_Length"), ArrayLib, {{TEXT("TargetArray"), W.Get(Vars::NewHits)}});
  W.If(W.Op(TEXT("Greater_IntInt"), Count, TEXT("0")));
  W.Add(Vars::Hits, Count);
  W.Set(Vars::Trauma, W.Op(TEXT("FMin"), TEXT("1.0"), W.Op(TEXT("Add_DoubleDouble"), W.Get(Vars::Trauma), W.At(Vars::Shake, Move))));
  const FString Hitstop = W.At(Vars::Hitstop, Move);
  W.If(W.Op(TEXT("Greater_IntInt"), Hitstop, TEXT("0")));
  W.Set(Vars::Freeze, Hitstop);
  const FString Slow = W.Get(Vars::FreezeDilation);
  W.Set(TEXT("CustomTimeDilation"), Slow);
  W.ForEach(W.Get(Vars::NewHits), [&](const FString &Each) { W.Set(TEXT("CustomTimeDilation"), Slow, ActorClass, Each); });
  W.Call(TEXT("Array_Append"), ArrayLib, {{TEXT("TargetArray"), W.Get(Vars::Frozen)}, {TEXT("SourceArray"), W.Get(Vars::NewHits)}});
  return W.S;
}
} // namespace

TSharedPtr<FJsonObject> Recipe(const FSpec &Spec, const FString &Camera, const FProperty *Team) {
  using namespace McpRecipeSteps;
  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
  Out->SetStringField(TEXT("description"), TEXT("Combat feel: a frame-data moveset with combos, an input buffer, hit pause and camera shake."));
  Out->SetStringField(TEXT("tag"), TEXT("CombatFeel"));
  Out->SetArrayField(TEXT("variables"), Variables(Spec));
  const TSharedPtr<FJsonObject> Hit = MakeShared<FJsonObject>();
  Hit->SetStringField(TEXT("name"), TEXT("OnCombatHit"));
  Hit->SetArrayField(TEXT("parameters"), {Pin(TEXT("Victim"), ActorType), Pin(TEXT("Move"), TEXT("Int"))});
  Out->SetArrayField(TEXT("dispatchers"), {MakeShared<FJsonValueObject>(Hit)});
  // The cast's output pin is named for the class as the editor shows it (UK2Node_DynamicCast).
  const UClass *Side = Team ? LoadObject<UClass>(nullptr, *Spec.TeamClass) : nullptr;
  const FString SideCast = Side ? TEXT("As") + Side->GetDisplayNameText().ToString() : FString();
  const TPair<FString, FString> Differs = Team ? TeamDiffers(*Team) : TPair<FString, FString>();
  Out->SetArrayField(TEXT("functions"),
                     {Function(TEXT("fia"), TEXT("FeelInArc"), {Pin(TEXT("Target"), ActorType), Pin(TEXT("Move"), TEXT("Int"))}, {Pin(TEXT("In"), TEXT("Bool"))}, true, InArcSteps()),
                      Function(TEXT("fst"), TEXT("FeelStart"), {Pin(TEXT("To"), TEXT("Int"))}, {}, false, StartSteps()),
                      Function(TEXT("fuf"), TEXT("FeelUnfreeze"), {}, {}, false, UnfreezeSteps()),
                      Function(TEXT("fsk"), TEXT("FeelStrike"), {}, {}, false, StrikeSteps(Spec, SideCast, Differs.Key, Differs.Value)),
                      Function(TEXT("fcs"), TEXT("CombatStep"), {Pin(TEXT("Input"), TEXT("Int"))}, {}, false, StepFunction(Spec))});
  const TSharedPtr<FJsonObject> Hook = MakeShared<FJsonObject>();
  Hook->SetStringField(TEXT("id"), TEXT("fbBegin"));
  Hook->SetStringField(TEXT("event"), TEXT("BeginPlay"));
  Out->SetArrayField(TEXT("hooks"), {MakeShared<FJsonValueObject>(Hook)});
  Out->SetArrayField(TEXT("eventGraph"), EventGraph(Camera));
  return Out;
}
} // namespace McpFeel
