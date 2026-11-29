// Copyright (c) 2025 EngineWire Contributors
// The squad planner as the soldier's own graphs (McpTacticsPlan.h is the model they follow):
// - TacticsGather: the leader measures the squad (every soldier of its class with a Blackboard): hidden and peeking by
//   Visibility traces from the threat's eye to the soldier's feet raised to crouch and peek height (the threat and the
//   soldier ignored), its distance from the threat, its order, and whether it is on its way to its cover;
// - TacticsNearest / TacticsFarthest: the planner's two choices of a soldier, into TacticsBest;
// - TacticsWatch: Overwatch(K), TacticsOk false when it fails;
// - TacticsDecide: the domain compiled to straight-line code, a method's backtracking a saved and restored state;
// - TacticsCommand: each changed order onto its soldier's Blackboard (a move clears the cover it had);
// - TacticsPlan: the three in turn, run by the first soldier of the class on the plan timer.
// Each function's node ids start with its own prefix (pc, pf, pw, pd, pg, pk, pp) and its entry is "$<prefix>f".
#include "Domains/AI/Tactics/McpTacticsPlanGraphs.h"

namespace McpTactics::PlanGraph {
namespace {
FString Not(FWriter &W, const FString &A) { return W.Pure(TEXT("Not_PreBool"), MathLib, {{TEXT("A"), A}}); }
FString And(FWriter &W, const FString &A, const FString &B) { return W.Op(TEXT("BooleanAND"), A, B); }
FString Or(FWriter &W, const FString &A, const FString &B) { return W.Op(TEXT("BooleanOR"), A, B); }
FString IsValid(FWriter &W, const FString &Object) { return W.Pure(TEXT("IsValid"), SystemLib, {{TEXT("Object"), Object}}); }
FString IntIs(FWriter &W, const FString &A, const FString &B) { return W.Op(TEXT("EqualEqual_IntInt"), A, B); }
FString IndexOf(const FString &Element) { return Element.Replace(TEXT("Array Element"), TEXT("Array Index")); }
FString Up(FWriter &W, const FString &Z) { return W.Pure(TEXT("MakeVector"), MathLib, {{TEXT("Z"), Z}}); }
FString VAdd(FWriter &W, const FString &A, const FString &B) { return W.Op(TEXT("Add_VectorVector"), A, B); }
FString Order(const EOrder O) { return FString::FromInt(int32(O)); }
// An array function's item pin is a wildcard that takes no literal: a literal goes in through a typed literal node.
FString Typed(FWriter &W, const FString &Item) {
  if (Item.StartsWith(TEXT("$"))) {
    return Item;
  }
  const bool bBool = Item == TEXT("true") || Item == TEXT("false");
  return W.Pure(bBool ? TEXT("MakeLiteralBool") : TEXT("MakeLiteralInt"), SystemLib, {{TEXT("Value"), Item}});
}
void Put(FWriter &W, const TCHAR *Array, const FString &Index, const FString &Item) {
  W.Call(TEXT("Array_Set"), ArrayLib, {{TEXT("TargetArray"), W.Get(Array)}, {TEXT("Index"), Index}, {TEXT("Item"), Typed(W, Item)}, {TEXT("bSizeToFit"), TEXT("false")}});
}
void Append(FWriter &W, const TCHAR *Array, const FString &Item) {
  W.Call(TEXT("Array_Add"), ArrayLib, {{TEXT("TargetArray"), W.Get(Array)}, {TEXT("NewItem"), Typed(W, Item)}});
}
void Clear(FWriter &W, const TCHAR *Array) { W.Call(TEXT("Array_Clear"), ArrayLib, {{TEXT("TargetArray"), W.Get(Array)}}); }
FString Board(FWriter &W, const FString &Of) { return W.Pure(TEXT("GetBlackboard"), Helpers, {{TEXT("Target"), Of}}); }
// A ForLoop from First to Last: Body writes the body from the index pin; the flow goes on from Completed.
void For(FWriter &W, const FString &First, const FString &Last, TFunctionRef<void(const FString &Index)> Body) {
  const FString I = W.Id();
  W.Feed(I, W.S.Node(I, TEXT("ForLoop")), {{TEXT("FirstIndex"), First}, {TEXT("LastIndex"), Last}});
  W.Join(I);
  W.Open = {FWriter::PinOf(I, TEXT("LoopBody"))};
  Body(FWriter::PinOf(I, TEXT("Index")));
  W.Open = {FWriter::PinOf(I, TEXT("Completed"))};
}
// The soldier at Index is not on its way and no task has ordered it.
FString Free(FWriter &W, const FString &Index) { return And(W, Not(W, W.At(Vars::Moving, Index)), Not(W, W.At(Vars::Tasked, Index))); }
FString Advancing(FWriter &W, const FString &Index) {
  return And(W, W.At(Vars::Moving, Index), IntIs(W, W.At(Vars::Now, Index), Order(EOrder::Advance)));
}
void Save(FWriter &W) {
  W.Set(Vars::SavedNext, W.Get(Vars::Next));
  W.Set(Vars::SavedTasked, W.Get(Vars::Tasked));
}
void Restore(FWriter &W) {
  W.Set(Vars::Next, W.Get(Vars::SavedNext));
  W.Set(Vars::Tasked, W.Get(Vars::SavedTasked));
}
void Task(FWriter &W, const FString &Index, EOrder O) {
  Put(W, Vars::Next, Index, Order(O));
  Put(W, Vars::Tasked, Index, TEXT("true"));
}
// TacticsBest: the first soldier passing When with the best distance by Better (Dist against TacticsBestDist), or -1.
FSteps Choose(const TCHAR *Prefix, TFunctionRef<FString(FWriter &, const FString &Index)> When, const TCHAR *Better) {
  FWriter W(Prefix, FString::Printf(TEXT("$%sf.then"), Prefix));
  W.Set(Vars::Best, TEXT("-1"));
  W.Set(Vars::BestDist, TEXT("0"));
  W.ForEach(W.Get(Vars::Dist), [&](const FString &Dist) {
    const FString Index = IndexOf(Dist);
    const FString First = W.Op(TEXT("Less_IntInt"), W.Get(Vars::Best), TEXT("0"));
    W.If(And(W, When(W, Index), Or(W, First, W.Op(Better, Dist, W.Get(Vars::BestDist)))));
    W.Set(Vars::Best, Index);
    W.Set(Vars::BestDist, Dist);
  });
  return W.S;
}
} // namespace

FSteps NearestFunction() {
  return Choose(TEXT("pc"), [](FWriter &W, const FString &I) { return And(W, Free(W, I), And(W, W.At(Vars::Hidden, I), W.At(Vars::Peek, I))); }, TEXT("Less_DoubleDouble"));
}
FSteps FarthestFunction() {
  return Choose(TEXT("pf"), [](FWriter &W, const FString &I) { return And(W, Free(W, I), W.Op(TEXT("Greater_DoubleDouble"), W.At(Vars::Dist, I), W.Get(Vars::Engage))); },
                TEXT("Greater_DoubleDouble"));
}

FSteps WatchFunction() {
  FWriter W(TEXT("pw"), TEXT("$pwf.then"));
  W.Set(Vars::Ok, TEXT("true"));
  For(W, TEXT("1"), W.Get(Vars::Overwatch), [&](const FString &) {
    W.Call(Nearest, FString(), {});
    const FString None = W.If(W.Op(TEXT("GreaterEqual_IntInt"), W.Get(Vars::Best), TEXT("0")));
    Task(W, W.Get(Vars::Best), EOrder::Suppress);
    const TArray<FString> Done = W.Open;
    W.Open = {None};
    W.Set(Vars::Ok, TEXT("false"));
    W.Open.Append(Done);
  });
  return W.S;
}

FSteps DecideFunction() {
  FWriter W(TEXT("pd"), TEXT("$pdf.then"));
  W.Set(Vars::Next, W.Get(Vars::Now));
  Clear(W, Vars::Tasked);
  W.Set(Vars::Exposed, TEXT("false"));
  W.Set(Vars::Advancing, TEXT("0"));
  W.ForEach(W.Get(Vars::Hidden), [&](const FString &Hidden) {
    const FString Index = IndexOf(Hidden);
    Append(W, Vars::Tasked, TEXT("false"));
    const FString NotAdvancing = W.If(Advancing(W, Index));
    W.Add(Vars::Advancing, TEXT("1"));
    W.Open.Add(NotAdvancing);
    W.If(And(W, Not(W, W.At(Vars::Moving, Index)), Not(W, Hidden))); // Recover's TakeCover, for each exposed soldier
    Task(W, Index, EOrder::Cover);
    W.Set(Vars::Exposed, TEXT("true"));
  });
  const FString Recovered = W.If(Not(W, W.Get(Vars::Exposed)));
  // Advance: [Overwatch(K), Bound(B)], B = maxBounders less those advancing.
  const FString Room = W.Op(TEXT("Subtract_IntInt"), W.Get(Vars::MaxBounders), W.Get(Vars::Advancing));
  W.Call(Farthest, FString(), {});
  const FString NoAdvance = W.If(And(W, W.Op(TEXT("GreaterEqual_IntInt"), W.Get(Vars::Best), TEXT("0")), W.Op(TEXT("GreaterEqual_IntInt"), Room, TEXT("1"))));
  Save(W);
  W.Call(Watch, FString(), {});
  W.Call(Farthest, FString(), {});
  const FString Failed = W.If(And(W, W.Get(Vars::Ok), W.Op(TEXT("GreaterEqual_IntInt"), W.Get(Vars::Best), TEXT("0"))));
  For(W, TEXT("1"), W.Op(TEXT("Subtract_IntInt"), W.Get(Vars::MaxBounders), W.Get(Vars::Advancing)), [&](const FString &) {
    W.Call(Farthest, FString(), {});
    W.If(W.Op(TEXT("GreaterEqual_IntInt"), W.Get(Vars::Best), TEXT("0")));
    Task(W, W.Get(Vars::Best), EOrder::Advance);
  });
  const TArray<FString> Advanced = W.Open;
  // Advance's decomposition failed: back to the state before it.
  W.Open = {Failed};
  Restore(W);
  W.Open.Add(NoAdvance);
  // Guard: [Overwatch(K)] while soldiers advance; Recall when it fails.
  const FString NoGuard = W.If(W.Op(TEXT("Greater_IntInt"), W.Get(Vars::Advancing), TEXT("0")));
  Save(W);
  W.Call(Watch, FString(), {});
  const FString Guarded = W.If(Not(W, W.Get(Vars::Ok)));
  Restore(W);
  W.ForEach(W.Get(Vars::Hidden), [&](const FString &Hidden) {
    const FString Index = IndexOf(Hidden);
    W.If(Advancing(W, Index));
    Put(W, Vars::Next, Index, Order(EOrder::Cover));
  });
  // Rest: every free soldier suppresses when it can, else holds.
  W.Open.Append(Advanced);
  W.Open.Append({Recovered, NoGuard, Guarded});
  W.ForEach(W.Get(Vars::Hidden), [&](const FString &Hidden) {
    const FString Index = IndexOf(Hidden);
    W.If(Free(W, Index));
    Put(W, Vars::Next, Index,
        W.Pure(TEXT("SelectInt"), MathLib, {{TEXT("A"), Order(EOrder::Suppress)}, {TEXT("B"), Order(EOrder::Hold)}, {TEXT("bPickA"), And(W, Hidden, W.At(Vars::Peek, Index))}}));
  });
  return W.S;
}

FSteps GatherFunction(const FString &SoldierClass) {
  FWriter W(TEXT("pg"), TEXT("$pgf.then"));
  for (const TCHAR *Array : {Vars::Squad, Vars::Hidden, Vars::Peek, Vars::Moving, Vars::Dist, Vars::Now}) {
    Clear(W, Array);
  }
  W.Set(Vars::Foe, W.Get(ThreatKey));
  const FString Known = W.If(Not(W, IsValid(W, W.Get(Vars::Foe))));
  W.Set(Vars::Foe, W.Pure(TEXT("GetPlayerPawn"), StaticsLib, {{TEXT("PlayerIndex"), TEXT("0")}}));
  W.Open.Add(Known);
  W.If(IsValid(W, W.Get(Vars::Foe)));
  const FString All = W.Call(TEXT("GetAllActorsOfClass"), StaticsLib, {{TEXT("ActorClass"), SoldierClass}});
  W.ForEach(FWriter::PinOf(All, TEXT("OutActors")), [&](const FString &Each) {
    const FString Pawn = CastToPawn(W, Each);
    const FString Of = Board(W, Each);
    W.If(And(W, IsValid(W, Pawn), IsValid(W, Of)));
    const FString Feet = W.Pure(TEXT("GetNavAgentLocation"), PawnClass, {{TEXT("self"), Pawn}});
    const FString Threat = W.Pure(TEXT("K2_GetActorLocation"), McpRecipeSteps::ActorClass, {{TEXT("self"), W.Get(Vars::Foe)}});
    const FString Eye = VAdd(W, Threat, Up(W, W.Get(Vars::ThreatEye)));
    Clear(W, Vars::Ignore);
    Append(W, Vars::Ignore, W.Get(Vars::Foe));
    Append(W, Vars::Ignore, Each);
    const auto Trace = [&](const TCHAR *Height) {
      const FString Id = W.Call(TEXT("LineTraceSingle"), SystemLib,
                                {{TEXT("Start"), Eye}, {TEXT("End"), VAdd(W, Feet, Up(W, W.Get(Height)))}, {TEXT("TraceChannel"), TEXT("TraceTypeQuery1")},
                                 {TEXT("ActorsToIgnore"), W.Get(Vars::Ignore)}, {TEXT("bIgnoreSelf"), TEXT("false")}});
      return FWriter::PinOf(Id, TEXT("ReturnValue"));
    };
    const FString Crouch = Trace(Vars::Crouch);
    const FString Stand = Trace(Vars::PeekHeight);
    const FString Now = W.Pure(TEXT("GetValueAsInt"), BoardClass, {{TEXT("self"), Of}, {TEXT("KeyName"), OrderKey}});
    const FString Moves = Or(W, IntIs(W, Now, Order(EOrder::Cover)), IntIs(W, Now, Order(EOrder::Advance)));
    const FString Set = W.Pure(TEXT("IsVectorValueSet"), BoardClass, {{TEXT("self"), Of}, {TEXT("KeyName"), CoverKey}});
    const FString Cover = W.Pure(TEXT("GetValueAsVector"), BoardClass, {{TEXT("self"), Of}, {TEXT("KeyName"), CoverKey}});
    const FString Away = W.Op(TEXT("Greater_DoubleDouble"), W.Pure(TEXT("Vector_Distance2D"), MathLib, {{TEXT("V1"), Feet}, {TEXT("V2"), Cover}}), W.Get(Vars::Arrive));
    Append(W, Vars::Squad, Pawn);
    Append(W, Vars::Hidden, Crouch);
    Append(W, Vars::Peek, Not(W, Stand));
    Append(W, Vars::Moving, And(W, Moves, And(W, Set, Away)));
    Append(W, Vars::Dist, W.Pure(TEXT("Vector_Distance"), MathLib, {{TEXT("V1"), Feet}, {TEXT("V2"), Threat}}));
    Append(W, Vars::Now, Now);
  });
  return W.S;
}

FSteps CommandFunction() {
  FWriter W(TEXT("pk"), TEXT("$pkf.then"));
  W.ForEach(W.Get(Vars::Squad), [&](const FString &Each) {
    const FString Index = IndexOf(Each);
    const FString Of = Board(W, Each);
    const FString Next = W.At(Vars::Next, Index);
    W.If(And(W, IsValid(W, Of), W.Op(TEXT("NotEqual_IntInt"), Next, W.At(Vars::Now, Index))));
    const FString Stays = W.If(Or(W, IntIs(W, Next, Order(EOrder::Cover)), IntIs(W, Next, Order(EOrder::Advance))));
    W.Call(TEXT("ClearValue"), BoardClass, {{TEXT("self"), Of}, {TEXT("KeyName"), CoverKey}});
    W.Open.Add(Stays);
    W.Call(TEXT("SetValueAsInt"), BoardClass, {{TEXT("self"), Of}, {TEXT("KeyName"), OrderKey}, {TEXT("IntValue"), Next}});
  });
  return W.S;
}

FSteps PlanFunction() {
  FWriter W(TEXT("pp"), TEXT("$ppf.then"));
  W.Call(Gather, FString(), {});
  W.Call(Decide, FString(), {});
  W.Call(Command, FString(), {});
  return W.S;
}

void Start(FWriter &W, const FString &SoldierClass) {
  const FString Alone = W.If(W.Get(Vars::Planning));
  const FString Timer = W.Call(TEXT("K2_SetTimerDelegate"), SystemLib, {{TEXT("Time"), W.Get(Vars::PlanPeriod)}, {TEXT("bLooping"), TEXT("true")}});
  const TSharedPtr<FJsonObject> Tick = W.S.Node(TEXT("ptTick"), TEXT("CreateDelegate"), TEXT("K2_SetTimerDelegate"), SystemLib);
  Tick->SetStringField(TEXT("pinName"), TEXT("Delegate"));
  Tick->SetStringField(TEXT("eventName"), TEXT("TacticsTick"));
  W.S.Link(TEXT("$ptTick.OutputDelegate"), FWriter::PinOf(Timer, TEXT("Delegate")));
  W.Open = {Alone};
  const FString Of = Board(W, W.Self());
  W.If(IsValid(W, Of));
  W.Call(TEXT("SetValueAsInt"), BoardClass, {{TEXT("self"), Of}, {TEXT("KeyName"), OrderKey}, {TEXT("IntValue"), Order(EOrder::Cover)}});
  // The squad's leader: the first soldier of the class the level lists.
  W.Open = {TEXT("$ptTick_event.then")};
  const FString All = W.Call(TEXT("GetAllActorsOfClass"), StaticsLib, {{TEXT("ActorClass"), SoldierClass}});
  const FString Squad = FWriter::PinOf(All, TEXT("OutActors"));
  W.If(W.Op(TEXT("Greater_IntInt"), W.Pure(TEXT("Array_Length"), ArrayLib, {{TEXT("TargetArray"), Squad}}), TEXT("0")));
  const FString First = W.Pure(TEXT("Array_Get"), ArrayLib, {{TEXT("TargetArray"), Squad}, {TEXT("Index"), TEXT("0")}}, TEXT("Item"));
  W.If(W.Op(TEXT("EqualEqual_ObjectObject"), First, W.Self()));
  W.Call(Plan, FString(), {});
}

} // namespace McpTactics::PlanGraph
