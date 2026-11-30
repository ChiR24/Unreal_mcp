// Copyright (c) 2025 EngineWire Contributors
// The squad's cover as one assignment, in the soldier's own graphs (Assign in McpTacticsModel.cpp is the model):
// - CoverAsk (the leader, each period): every soldier ordered to cover that has none, or that is seen where it holds,
//   drops its claim; the cover query runs for each in all-matching mode, its answers coming back as TacticsCoverFound;
// - TacticsCoverFound: the points that soldier can reach in full, with their path lengths; once the last answer is in,
//   TacticsCoverPrepare and the search, a slice a frame (a latent Delay back into it), then each soldier's point onto its
//   Blackboard, which its tree moves to;
// - TacticsCoverPrepare: each soldier's options by path length, the soldiers fewest options first, and the least each
//   depth can still add;
// - TacticsCoverSearch: the branch and bound of Assign as a loop over an explicit stack, at most TacticsCoverSlice
//   steps a call, so no frame runs long; TacticsCoverFits: whether a point keeps the spacing from those picked.
// Node ids: pq, pa, ps for the functions; the event graph's share the soldier recipe's writer.
#include "Domains/AI/Tactics/McpTacticsPlanGraphs.h"

namespace McpTactics::PlanGraph {
namespace {
const TCHAR *const Penalty = TEXT("10000000"); // as Assign's: a soldier left without cover

FString Len(FWriter &W, const TCHAR *Array) { return W.Pure(TEXT("Array_Length"), ArrayLib, {{TEXT("TargetArray"), W.Get(Array)}}); }
FString Int(FWriter &W, const TCHAR *Fn, const FString &A, const FString &B) { return W.Op(Fn, A, B); }
FString Plus(FWriter &W, const FString &A, const FString &B) { return W.Op(TEXT("Add_IntInt"), A, B); }
FString Real(FWriter &W, const FString &A, const FString &B) { return W.Op(TEXT("Add_DoubleDouble"), A, B); }
void Swap(FWriter &W, const TCHAR *Array, const FString &Slot) {
  W.Call(TEXT("Array_Swap"), ArrayLib, {{TEXT("TargetArray"), W.Get(Array)}, {TEXT("FirstIndex"), Plus(W, Slot, TEXT("-1"))}, {TEXT("SecondIndex"), Slot}});
}
// Moves the last item of Array back past every one from From on that Key ranks after it: an insertion, so stable.
void Settle(FWriter &W, const TCHAR *Array, const FString &From, TFunctionRef<FString(const FString &Item)> Key, const TCHAR *After) {
  W.Set(Vars::Slot, Plus(W, Len(W, Array), TEXT("-1")));
  const FString Slot = W.Get(Vars::Slot);
  const FString Before = W.At(Array, W.Op(TEXT("Max"), Plus(W, Slot, TEXT("-1")), TEXT("0")));
  While(W, And(W, Int(W, TEXT("Greater_IntInt"), Slot, From), W.Op(After, Key(Before), Key(W.At(Array, Slot)))), [&] {
    Swap(W, Array, W.Get(Vars::Slot));
    W.Add(Vars::Slot, TEXT("-1"));
  });
}
} // namespace

FSteps FitsFunction() {
  FWriter W(TEXT("pq"), TEXT("$pqf.then"));
  W.Set(Vars::Clear, TEXT("true"));
  W.ForEach(W.Get(Vars::Picking), [&](const FString &Picked) {
    W.If(Int(W, TEXT("GreaterEqual_IntInt"), Picked, TEXT("0")));
    const FString Apart = W.Pure(TEXT("Vector_Distance"), MathLib, {{TEXT("V1"), W.At(Vars::At, Picked)}, {TEXT("V2"), W.At(Vars::At, TEXT("$pqf.Entry"))}});
    W.If(Or(W, W.Op(TEXT("Less_DoubleDouble"), Apart, W.Get(Vars::Spacing)), W.Op(TEXT("LessEqual_DoubleDouble"), Apart, TEXT("0"))));
    W.Set(Vars::Clear, TEXT("false"));
  });
  return W.S;
}

FSteps PrepareFunction() {
  FWriter W(TEXT("pa"), TEXT("$paf.then"));
  for (const TCHAR *Array : {Vars::Options, Vars::First, Vars::Count, Vars::Order, Vars::Least, Vars::Cursor, Vars::CostAt, Vars::Picking, Vars::Pick}) {
    Clear(W, Array);
  }
  const FString Last = Plus(W, W.Get(Vars::Soldiers), TEXT("-1"));
  For(W, TEXT("0"), Last, [&](const FString &M) {
    Append(W, Vars::First, Len(W, Vars::Options));
    W.ForEach(W.Get(Vars::Owner), [&](const FString &Whose) {
      W.If(IntIs(W, Whose, M));
      Append(W, Vars::Options, IndexOf(Whose));
      Settle(W, Vars::Options, W.At(Vars::First, M), [&](const FString &Entry) { return W.At(Vars::Cost, Entry); }, TEXT("Greater_DoubleDouble"));
    });
    Append(W, Vars::Count, W.Op(TEXT("Subtract_IntInt"), Len(W, Vars::Options), W.At(Vars::First, M)));
    Append(W, Vars::Order, M);
    Settle(W, Vars::Order, TEXT("0"), [&](const FString &Soldier) { return W.At(Vars::Count, Soldier); }, TEXT("Greater_IntInt"));
    Append(W, Vars::Picking, TEXT("-1"));
    Append(W, Vars::Pick, TEXT("-1"));
  });
  for (const TCHAR *Array : {Vars::Least, Vars::Cursor, Vars::CostAt}) {
    W.Call(TEXT("Array_Resize"), ArrayLib, {{TEXT("TargetArray"), W.Get(Array)}, {TEXT("Size"), Plus(W, W.Get(Vars::Soldiers), TEXT("1"))}});
  }
  // Least[D]: Least[D + 1] and the cheapest option of the soldier at depth D, or the penalty when it has none.
  For(W, TEXT("0"), Last, [&](const FString &I) {
    const FString D = W.Op(TEXT("Subtract_IntInt"), Last, I);
    const FString M = W.At(Vars::Order, D);
    const FString Below = W.At(Vars::Least, Plus(W, D, TEXT("1")));
    const FString None = W.If(Int(W, TEXT("Greater_IntInt"), W.At(Vars::Count, M), TEXT("0")));
    Put(W, Vars::Least, D, Real(W, Below, W.At(Vars::Cost, W.At(Vars::Options, W.At(Vars::First, M)))));
    const TArray<FString> Some = W.Open;
    W.Open = {None};
    Put(W, Vars::Least, D, Real(W, Below, Penalty));
    W.Open.Append(Some);
  });
  W.Set(Vars::BestCost, TEXT("1e300"));
  W.Set(Vars::Nodes, TEXT("0"));
  W.Set(Vars::Depth, TEXT("0"));
  W.Set(Vars::Enter, TEXT("true"));
  W.Set(Vars::Solving, TEXT("true"));
  return W.S;
}

// One call of Assign's Go is a step that enters a depth (count the node, prune, record a full assignment, or start
// its options); every other step walks a depth's options on: the next one clear of the picks, then none, then back up.
FSteps SearchFunction() {
  FWriter W(TEXT("ps"), TEXT("$psf.then"));
  W.Set(Vars::Work, TEXT("0"));
  const FString Going = And(W, Int(W, TEXT("GreaterEqual_IntInt"), W.Get(Vars::Depth), TEXT("0")), Int(W, TEXT("Less_IntInt"), W.Get(Vars::Work), W.Get(Vars::Slice)));
  While(W, Going, [&] {
    W.Add(Vars::Work, TEXT("1"));
    const FString D = W.Get(Vars::Depth);
    const FString Walk = W.If(W.Get(Vars::Enter));
    W.Set(Vars::Enter, TEXT("false"));
    W.Add(Vars::Nodes, TEXT("1"));
    const FString Bound = Real(W, W.At(Vars::CostAt, D), W.At(Vars::Least, D));
    const FString Kept = W.If(Or(W, Int(W, TEXT("Greater_IntInt"), W.Get(Vars::Nodes), W.Get(Vars::Budget)), W.Op(TEXT("GreaterEqual_DoubleDouble"), Bound, W.Get(Vars::BestCost))));
    W.Add(Vars::Depth, TEXT("-1"));
    TArray<FString> Ends = W.Open;
    W.Open = {Kept};
    const FString Inner = W.If(IntIs(W, D, W.Get(Vars::Soldiers)));
    W.Set(Vars::BestCost, W.At(Vars::CostAt, D));
    W.Set(Vars::Pick, W.Get(Vars::Picking));
    W.Add(Vars::Depth, TEXT("-1"));
    Ends.Append(W.Open);
    W.Open = {Inner};
    Put(W, Vars::Cursor, D, TEXT("0"));
    Ends.Append(W.Open);
    W.Open = {Walk};
    const FString M = W.At(Vars::Order, D);
    const FString Cursor = W.At(Vars::Cursor, D);
    const FString Has = Int(W, TEXT("Less_IntInt"), Cursor, W.At(Vars::Count, M));
    const FString Entry = W.At(Vars::Options, Plus(W, W.At(Vars::First, M), Cursor));
    Put(W, Vars::Picking, M, TEXT("-1"));
    W.Set(Vars::Searching, Has);
    While(W, W.Get(Vars::Searching), [&] {
      W.Add(Vars::Work, TEXT("1"));
      W.Call(Fits, FString(), {{TEXT("Entry"), Entry}});
      const FString Taken = W.If(Not(W, W.Get(Vars::Clear)));
      Put(W, Vars::Cursor, D, Plus(W, Cursor, TEXT("1")));
      W.Set(Vars::Searching, Has);
      const TArray<FString> On = W.Open;
      W.Open = {Taken};
      W.Set(Vars::Searching, TEXT("false"));
      W.Open.Append(On);
    });
    const FString Spent = W.If(Has);
    Put(W, Vars::Picking, M, Entry);
    Put(W, Vars::CostAt, Plus(W, D, TEXT("1")), Real(W, W.At(Vars::CostAt, D), W.At(Vars::Cost, Entry)));
    TArray<FString> Down = W.Open;
    W.Open = {Spent};
    const FString Back = W.If(IntIs(W, Cursor, W.At(Vars::Count, M)));
    Put(W, Vars::CostAt, Plus(W, D, TEXT("1")), Real(W, W.At(Vars::CostAt, D), Penalty));
    Down.Append(W.Open);
    W.Open = {Back};
    W.Add(Vars::Depth, TEXT("-1"));
    Ends.Append(W.Open);
    // Into the option picked (or none): the cursor past it, a depth down.
    W.Open = Down;
    Put(W, Vars::Cursor, D, Plus(W, Cursor, TEXT("1")));
    W.Add(Vars::Depth, TEXT("1"));
    W.Set(Vars::Enter, TEXT("true"));
    Ends.Append(W.Open);
    W.Open = Ends;
  });
  W.Set(Vars::Solving, Int(W, TEXT("GreaterEqual_IntInt"), W.Get(Vars::Depth), TEXT("0")));
  return W.S;
}
} // namespace McpTactics::PlanGraph
