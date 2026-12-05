// Copyright (c) 2025 EngineWire Contributors
// The vertical slice's director as a behaviour recipe (McpBlueprintBehaviour::Author), built from its spec with plain
// engine nodes, so it runs in a packaged game with no plugin code of ours.
//   SliceNear(Target, At) -> Near: Target is valid and At lies in its bounds grown by Reach.
//   SliceSay(Text): the text on screen for 4 s.
//   DirectorStep(At): McpSlice::Step, one Branch per key, treasure, door and goal in that order, then the win.
#include "Domains/Blueprint/Slice/McpSlice.h"
#include "Domains/Blueprint/Slice/McpSliceSteps.h"

namespace McpSlice {
namespace {
TSharedPtr<FJsonValue> Variable(const FString &Name, const FString &Type, const FString &Default, bool bEditable) {
  return McpRecipeSteps::Variable(Name, Type, Default, bEditable, TEXT("Slice"));
}

McpRecipeSteps::FSteps NearSteps() {
  using namespace McpRecipeSteps;
  FSteps S;
  S.Call(TEXT("snValid"), TEXT("IsValid"), SystemLib);
  S.Call(TEXT("snBounds"), TEXT("GetActorBounds"), ActorClass, {{TEXT("bOnlyCollidingComponents"), TEXT("false")}});
  const FString Reach = S.Get(TEXT("snReach"), TEXT("Reach"));
  S.Call(TEXT("snGrow"), TEXT("Conv_DoubleToVector"), MathLib);
  S.Call(TEXT("snExtent"), TEXT("Add_VectorVector"), MathLib);
  S.Call(TEXT("snInside"), TEXT("IsPointInBox"), MathLib);
  S.Call(TEXT("snBoth"), TEXT("BooleanAND"), MathLib);
  for (const TPair<FString, FString> &L : TArray<TPair<FString, FString>>{
           {TEXT("$snr.Target"), TEXT("$snValid.Object")}, {TEXT("$snr.Target"), TEXT("$snBounds.self")}, {Reach, TEXT("$snGrow.InDouble")},
           {TEXT("$snBounds.BoxExtent"), TEXT("$snExtent.A")}, {TEXT("$snGrow.ReturnValue"), TEXT("$snExtent.B")}, {TEXT("$snr.At"), TEXT("$snInside.Point")},
           {TEXT("$snBounds.Origin"), TEXT("$snInside.BoxOrigin")}, {TEXT("$snExtent.ReturnValue"), TEXT("$snInside.BoxExtent")},
           {TEXT("$snValid.ReturnValue"), TEXT("$snBoth.A")}, {TEXT("$snInside.ReturnValue"), TEXT("$snBoth.B")},
           {TEXT("$snBoth.ReturnValue"), TEXT("$snr_return.Near")}}) {
    S.Link(L.Key, L.Value);
  }
  return S;
}

McpRecipeSteps::FSteps SaySteps() {
  using namespace McpRecipeSteps;
  FSteps S;
  S.Call(TEXT("ssPrint"), TEXT("PrintString"), SystemLib, {{TEXT("Duration"), TEXT("4.0")}});
  S.Link(TEXT("$ssy.Text"), TEXT("$ssPrint.InString"));
  S.Then(TEXT("$ssy.then"), TEXT("ssPrint"));
  return S;
}

struct FStepWriter {
  const FSpec &Spec;
  McpRecipeSteps::FSteps S;
  TArray<FString> Exec = {TEXT("$sds.then")}; // the exec outputs that run on into the next rule

  // One rule: when Flag is unset, Slot touches At, and (for a door) its key type is held; then Body, and on to the next.
  void Rule(const FString &P, const FString &Slot, const FString &Flag, int32 HeldType, TFunctionRef<FString(const FString &)> Body) {
    S.Call(P + TEXT("Near"), TEXT("SliceNear"), FString());
    S.Link(S.Get(P + TEXT("Slot"), Slot), TEXT("$") + P + TEXT("Near.Target"));
    S.Link(TEXT("$sds.At"), TEXT("$") + P + TEXT("Near.At"));
    S.Call(P + TEXT("Fresh"), TEXT("Not_PreBool"), McpRecipeSteps::MathLib);
    S.Link(S.Get(P + TEXT("Flag"), Flag), TEXT("$") + P + TEXT("Fresh.A"));
    S.Call(P + TEXT("Go"), TEXT("BooleanAND"), McpRecipeSteps::MathLib);
    S.Link(TEXT("$") + P + TEXT("Near.Near"), TEXT("$") + P + TEXT("Go.A"));
    S.Link(TEXT("$") + P + TEXT("Fresh.ReturnValue"), TEXT("$") + P + TEXT("Go.B"));
    FString Condition = TEXT("$") + P + TEXT("Go.ReturnValue");
    if (HeldType != INDEX_NONE) {
      S.Call(P + TEXT("Has"), TEXT("Greater_IntInt"), McpRecipeSteps::MathLib, {{TEXT("B"), TEXT("0")}});
      S.Link(S.Get(P + TEXT("Held"), FString::Printf(TEXT("Held%d"), HeldType)), TEXT("$") + P + TEXT("Has.A"));
      S.Call(P + TEXT("Can"), TEXT("BooleanAND"), McpRecipeSteps::MathLib);
      S.Link(Condition, TEXT("$") + P + TEXT("Can.A"));
      S.Link(TEXT("$") + P + TEXT("Has.ReturnValue"), TEXT("$") + P + TEXT("Can.B"));
      Condition = TEXT("$") + P + TEXT("Can.ReturnValue");
    }
    S.Node(P + TEXT("If"), TEXT("Branch"));
    S.Link(Condition, TEXT("$") + P + TEXT("If.Condition"));
    for (const FString &From : Exec) {
      S.Link(From, TEXT("$") + P + TEXT("If.execute"));
    }
    S.Node(P + TEXT("Set"), TEXT("VariableSet"), Flag, FString(), {{*Flag, TEXT("true")}});
    Exec = {Body(S.Then(TEXT("$") + P + TEXT("If.then"), P + TEXT("Set"))), TEXT("$") + P + TEXT("If.else")};
  }

  // Counter += Delta.
  FString Count(const FString &P, const FString &Counter, const FString &From, bool bUp) {
    S.Call(P + TEXT("Sum"), bUp ? TEXT("Add_IntInt") : TEXT("Subtract_IntInt"), McpRecipeSteps::MathLib, {{TEXT("B"), TEXT("1")}});
    S.Link(S.Get(P + TEXT("Old"), Counter), TEXT("$") + P + TEXT("Sum.A"));
    S.Node(P + TEXT("Put"), TEXT("VariableSet"), Counter);
    S.Link(TEXT("$") + P + TEXT("Sum.ReturnValue"), TEXT("$") + P + TEXT("Put.") + Counter);
    return S.Then(From, P + TEXT("Put"));
  }

  // The actor taken or opened: hidden, its collision off; then the line on screen.
  FString Clear(const FString &P, const FString &Slot, const FString &From, const FString &Line) {
    S.Call(P + TEXT("Hide"), TEXT("SetActorHiddenInGame"), McpRecipeSteps::ActorClass, {{TEXT("bNewHidden"), TEXT("true")}});
    S.Call(P + TEXT("Pass"), TEXT("SetActorEnableCollision"), McpRecipeSteps::ActorClass, {{TEXT("bNewActorEnableCollision"), TEXT("false")}});
    const FString Who = S.Get(P + TEXT("Who"), Slot);
    S.Link(Who, TEXT("$") + P + TEXT("Hide.self"));
    S.Link(Who, TEXT("$") + P + TEXT("Pass.self"));
    return Say(P, S.Then(S.Then(From, P + TEXT("Hide")), P + TEXT("Pass")), Line);
  }

  FString Say(const FString &P, const FString &From, const FString &Line) {
    S.Call(P + TEXT("Say"), TEXT("SliceSay"), FString(), {{TEXT("Text"), Line}});
    return S.Then(From, P + TEXT("Say"));
  }
};

McpRecipeSteps::FSteps DirectorSteps(const FSpec &Spec) {
  FStepWriter W{Spec};
  for (int32 I = 0; I < Spec.Keys.Num(); ++I) {
    const FString P = FString::Printf(TEXT("k%d"), I), Held = FString::Printf(TEXT("Held%d"), Spec.Keys[I].Type);
    W.Rule(P, Slot(EKindOf::Key, I), FString::Printf(TEXT("Taken%d"), I), INDEX_NONE, [&](const FString &From) {
      return W.Clear(P, Slot(EKindOf::Key, I), W.Count(P, Held, From, true), FString::Printf(TEXT("Picked up the %s key"), *Spec.Types[Spec.Keys[I].Type]));
    });
  }
  for (int32 I = 0; I < Spec.Treasures.Num(); ++I) {
    const FString P = FString::Printf(TEXT("t%d"), I);
    W.Rule(P, Slot(EKindOf::Treasure, I), FString::Printf(TEXT("Got%d"), I), INDEX_NONE, [&](const FString &From) {
      return W.Clear(P, Slot(EKindOf::Treasure, I), W.Count(P, TEXT("Score"), From, true), TEXT("Treasure found"));
    });
  }
  for (int32 I = 0; I < Spec.Locks.Num(); ++I) {
    const FString P = FString::Printf(TEXT("l%d"), I), Held = FString::Printf(TEXT("Held%d"), Spec.Locks[I].Type);
    W.Rule(P, Slot(EKindOf::Lock, I), FString::Printf(TEXT("Opened%d"), I), Spec.Locks[I].Type, [&](const FString &From) {
      const FString Spent = Spec.Locks[I].bConsumes ? W.Count(P, Held, From, false) : From;
      return W.Clear(P, Slot(EKindOf::Lock, I), Spent, FString::Printf(TEXT("The %s key opened %s"), *Spec.Types[Spec.Locks[I].Type], *Spec.Locks[I].Name));
    });
  }
  for (int32 I = 0; I < Spec.Goals.Num(); ++I) {
    const FString P = FString::Printf(TEXT("g%d"), I);
    W.Rule(P, Slot(EKindOf::Goal, I), FString::Printf(TEXT("Reached%d"), I), INDEX_NONE,
           [&](const FString &From) { return W.Say(P, From, FString::Printf(TEXT("Reached %s"), *Spec.Goals[I].Name)); });
  }
  // The win: every goal reached, and every treasure when they are required.
  TArray<FString> Needed;
  for (int32 I = 0; I < Spec.Goals.Num(); ++I) {
    Needed.Add(W.S.Get(FString::Printf(TEXT("wg%d"), I), FString::Printf(TEXT("Reached%d"), I)));
  }
  for (int32 I = 0; Spec.bRequireTreasures && I < Spec.Treasures.Num(); ++I) {
    Needed.Add(W.S.Get(FString::Printf(TEXT("wt%d"), I), FString::Printf(TEXT("Got%d"), I)));
  }
  FString All = Needed[0];
  for (int32 I = 1; I < Needed.Num(); ++I) {
    const FString Id = FString::Printf(TEXT("wAnd%d"), I);
    W.S.Call(Id, TEXT("BooleanAND"), McpRecipeSteps::MathLib);
    W.S.Link(All, TEXT("$") + Id + TEXT(".A"));
    W.S.Link(Needed[I], TEXT("$") + Id + TEXT(".B"));
    All = TEXT("$") + Id + TEXT(".ReturnValue");
  }
  W.S.Node(TEXT("wIf"), TEXT("Branch"));
  W.S.Link(All, TEXT("$wIf.Condition"));
  for (const FString &From : W.Exec) {
    W.S.Link(From, TEXT("$wIf.execute"));
  }
  W.S.Node(TEXT("wSet"), TEXT("VariableSet"), TEXT("Won"), FString(), {{TEXT("Won"), TEXT("true")}});
  W.S.Then(TEXT("$wIf.then"), TEXT("wSet"));
  return W.S;
}
} // namespace

TSharedPtr<FJsonObject> Recipe(const FSpec &Spec) {
  using namespace McpRecipeSteps;
  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
  Out->SetStringField(TEXT("description"), TEXT("A vertical slice's director: keys, doors, treasures and goals played out."));
  Out->SetStringField(TEXT("tag"), TEXT("VerticalSlice"));
  TArray<TSharedPtr<FJsonValue>> Variables = {
      Variable(TEXT("SliceSpec"), TEXT("String"), Store(Spec), false), Variable(TEXT("Reach"), TEXT("Double"), FString::SanitizeFloat(Spec.Reach), true),
      Variable(TEXT("TimeLimit"), TEXT("Double"), FString::SanitizeFloat(Spec.TimeLimit), true), Variable(TEXT("NextLevel"), TEXT("String"), Spec.NextLevel, true),
      Variable(TEXT("Score"), TEXT("Int"), FString(), false), Variable(TEXT("Won"), TEXT("Bool"), FString(), false),
      Variable(TEXT("Done"), TEXT("Bool"), FString(), false)};
  for (int32 T = 0; T < Spec.Types.Num(); ++T) {
    Variables.Add(Variable(FString::Printf(TEXT("Held%d"), T), TEXT("Int"), FString(), false));
  }
  const TPair<EKindOf, const TArray<FEntity> *> Kinds[] = {
      {EKindOf::Key, &Spec.Keys}, {EKindOf::Lock, &Spec.Locks}, {EKindOf::Goal, &Spec.Goals}, {EKindOf::Treasure, &Spec.Treasures}};
  const TCHAR *FlagVars[] = {TEXT("Taken"), TEXT("Opened"), TEXT("Reached"), TEXT("Got")};
  for (int32 K = 0; K < 4; ++K) {
    for (int32 I = 0; I < Kinds[K].Value->Num(); ++I) {
      Variables.Add(Variable(Slot(Kinds[K].Key, I), FString(TEXT("Object:")) + ActorClass, FString(), true));
      Variables.Add(Variable(FString::Printf(TEXT("%s%d"), FlagVars[K], I), TEXT("Bool"), FString(), false));
    }
  }
  Out->SetArrayField(TEXT("variables"), Variables);
  TArray<TSharedPtr<FJsonValue>> Dispatchers;
  for (const TCHAR *Name : {TEXT("OnSliceWon"), TEXT("OnSliceLost")}) {
    const TSharedPtr<FJsonObject> D = MakeShared<FJsonObject>();
    D->SetStringField(TEXT("name"), Name);
    D->SetArrayField(TEXT("parameters"), {});
    Dispatchers.Add(MakeShared<FJsonValueObject>(D));
  }
  Out->SetArrayField(TEXT("dispatchers"), Dispatchers);
  Out->SetArrayField(TEXT("functions"),
                     {Function(TEXT("snr"), TEXT("SliceNear"), {Pin(TEXT("Target"), FString(TEXT("Object:")) + ActorClass), Pin(TEXT("At"), TEXT("Vector"))},
                               {Pin(TEXT("Near"), TEXT("Bool"))}, true, NearSteps()),
                      Function(TEXT("ssy"), TEXT("SliceSay"), {Pin(TEXT("Text"), TEXT("String"))}, {}, false, SaySteps()),
                      Function(TEXT("sds"), TEXT("DirectorStep"), {Pin(TEXT("At"), TEXT("Vector"))}, {}, false, DirectorSteps(Spec))});
  const TSharedPtr<FJsonObject> Hook = MakeShared<FJsonObject>();
  Hook->SetStringField(TEXT("id"), TEXT("sdBegin"));
  Hook->SetStringField(TEXT("event"), TEXT("BeginPlay"));
  Out->SetArrayField(TEXT("hooks"), {MakeShared<FJsonValueObject>(Hook)});
  Out->SetArrayField(TEXT("eventGraph"), EventGraph());
  return Out;
}
} // namespace McpSlice
