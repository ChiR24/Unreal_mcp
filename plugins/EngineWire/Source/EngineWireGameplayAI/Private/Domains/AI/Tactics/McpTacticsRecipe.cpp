// Copyright (c) 2025 EngineWire Contributors
// The Blueprint graphs of the squad, as recipes for McpBlueprintBehaviour::Author (plain engine nodes):
// - the soldier: on BeginPlay its AI controller runs the tree, the Blackboard gets TacticsThreat when one is set, and
//   the squad planner starts (McpTacticsPlanGraphs.cpp);
// - the threat context (ProvideSingleActor): the querier's Blackboard TacticsThreat, else the first player's pawn;
// - the claims context (ProvideLocationsSet): every other soldier's TacticsCover that is set, gathered in a local.
#include "Domains/AI/Tactics/McpTacticsPlanGraphs.h"

#include "BehaviorTree/BehaviorTree.h"
#include "EnvironmentQuery/EnvQuery.h"
#include "GameFramework/Character.h"

namespace McpTactics {
namespace {

TSharedPtr<FJsonObject> Shell(const TCHAR *Description, const TCHAR *RecipeTag) {
  using namespace McpRecipeSteps;
  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
  Out->SetStringField(TEXT("description"), Description);
  Out->SetStringField(TEXT("tag"), RecipeTag);
  return Out;
}
// An override of the parent's function: no signature of its own, so the parent's.
TSharedPtr<FJsonValue> Override(const FString &Id, const FString &Name, const McpRecipeSteps::FSteps &Steps, TArray<TSharedPtr<FJsonValue>> Locals = {}) {
  using namespace McpRecipeSteps;
  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
  Out->SetStringField(TEXT("id"), Id);
  Out->SetStringField(TEXT("functionName"), Name);
  if (Locals.Num() > 0) {
    Out->SetArrayField(TEXT("localVariables"), Locals);
  }
  Out->SetArrayField(TEXT("operations"), Steps.Out);
  return MakeShared<FJsonValueObject>(Out);
}
FString IsValid(McpRecipeSteps::FWriter &W, const FString &Object) { return W.Pure(TEXT("IsValid"), McpRecipeSteps::SystemLib, {{TEXT("Object"), Object}}); }
} // namespace

TSharedPtr<FJsonObject> SoldierRecipe(const UBehaviorTree &Tree, const UEnvQuery &Query, const UClass &Soldier, const FSpec &Spec) {
  using namespace McpRecipeSteps;
  const TSharedPtr<FJsonObject> Out = Shell(TEXT("Squad tactics: run the tree, tell it the threat, and plan the squad's fire and maneuver."), Tag);
  TArray<TSharedPtr<FJsonValue>> Variables = {Variable(ThreatKey, TEXT("Object:/Script/Engine.Actor"), FString(), true, TEXT("Tactics"))};
  Variables.Append(PlanGraph::Variables(Spec));
  Out->SetArrayField(TEXT("variables"), Variables);
  const bool bArmed = CastField<FBoolProperty>(Soldier.FindPropertyByName(WeaponTrigger)) != nullptr;
  Out->SetArrayField(TEXT("functions"), PlanGraph::Functions(Soldier.GetPathName(), bArmed, Soldier.IsChildOf(ACharacter::StaticClass())));
  const TSharedPtr<FJsonObject> Hook = MakeShared<FJsonObject>();
  Hook->SetStringField(TEXT("id"), TEXT("stBegin"));
  Hook->SetStringField(TEXT("event"), TEXT("BeginPlay"));
  Out->SetArrayField(TEXT("hooks"), {MakeShared<FJsonValueObject>(Hook)});
  FWriter W(TEXT("st"), TEXT("$stBegin.then"));
  const FString Controller = W.Pure(TEXT("GetAIController"), Helpers, {{TEXT("ControlledActor"), W.Self()}});
  W.If(IsValid(W, Controller));
  W.Call(TEXT("RunBehaviorTree"), TEXT("/Script/AIModule.AIController"), {{TEXT("self"), Controller}, {TEXT("BTAsset"), Tree.GetPathName()}});
  const FString Blackboard = W.Pure(TEXT("GetBlackboard"), Helpers, {{TEXT("Target"), W.Self()}});
  const FString Threat = W.Get(ThreatKey);
  const FString NoThreat = W.If(W.Op(TEXT("BooleanAND"), IsValid(W, Blackboard), IsValid(W, Threat)));
  W.Call(TEXT("SetValueAsObject"), BoardClass, {{TEXT("self"), Blackboard}, {TEXT("KeyName"), ThreatKey}, {TEXT("ObjectValue"), Threat}});
  W.Open.Add(NoThreat);
  PlanGraph::FireTimer(W);
  PlanGraph::Start(W, Soldier.GetPathName(), Query.GetPathName());
  Out->SetArrayField(TEXT("eventGraph"), W.S.Out);
  return Out;
}

TSharedPtr<FJsonObject> ThreatRecipe() {
  using namespace McpRecipeSteps;
  const TSharedPtr<FJsonObject> Out = Shell(TEXT("Squad tactics: the threat the querier's Blackboard names, else the player."), TEXT("SquadTacticsThreat"));
  FWriter W(TEXT("tq"), TEXT("$tqf.then"));
  const FString Blackboard = W.Pure(TEXT("GetBlackboard"), Helpers, {{TEXT("Target"), TEXT("$tqf.QuerierActor")}});
  const FString NoBoard = W.If(IsValid(W, Blackboard));
  const FString Object = W.Pure(TEXT("GetValueAsObject"), BoardClass, {{TEXT("self"), Blackboard}, {TEXT("KeyName"), ThreatKey}});
  const FString Cast = W.Id();
  const TSharedPtr<FJsonObject> Step = W.S.Node(Cast, TEXT("Cast"));
  Step->SetStringField(TEXT("targetClass"), TEXT("/Script/Engine.Actor"));
  Step->SetBoolField(TEXT("pure"), true);
  W.S.Link(Object, FWriter::PinOf(Cast, TEXT("Object")));
  const FString Actor = FWriter::PinOf(Cast, TEXT("AsActor"));
  const FString NoThreat = W.If(IsValid(W, Actor));
  W.Join(TEXT("tqf_return"));
  W.S.Link(Actor, TEXT("$tqf_return.ResultingActor"));
  const FString Player = W.Pure(TEXT("GetPlayerPawn"), StaticsLib, {{TEXT("PlayerIndex"), TEXT("0")}});
  W.S.Node(TEXT("tqElse"), TEXT("FunctionResult"));
  W.S.Link(NoBoard, TEXT("$tqElse.execute"));
  W.S.Link(NoThreat, TEXT("$tqElse.execute"));
  W.S.Link(Player, TEXT("$tqElse.ResultingActor"));
  Out->SetArrayField(TEXT("functions"), {Override(TEXT("tqf"), TEXT("ProvideSingleActor"), W.S)});
  return Out;
}

// Every pawn but the querier whose Blackboard has a cover claimed: the soldiers, found by the key rather than their
// class, so this context names no soldier class (the soldier names the tree, the tree the query, the query this
// context: naming the soldier back would close a loop of hard references).
TSharedPtr<FJsonObject> ClaimsRecipe() {
  using namespace McpRecipeSteps;
  const TSharedPtr<FJsonObject> Out = Shell(TEXT("Squad tactics: every other soldier's claimed cover."), TEXT("SquadTacticsClaims"));
  FWriter W(TEXT("cl"), TEXT("$clf.then"));
  const FString All = W.Call(TEXT("GetAllActorsOfClass"), StaticsLib, {{TEXT("ActorClass"), TEXT("/Script/Engine.Pawn")}});
  W.ForEach(FWriter::PinOf(All, TEXT("OutActors")), [&](const FString &Other) {
    const FString Blackboard = W.Pure(TEXT("GetBlackboard"), Helpers, {{TEXT("Target"), Other}});
    W.If(W.Op(TEXT("BooleanAND"), W.Op(TEXT("NotEqual_ObjectObject"), Other, TEXT("$clf.QuerierActor")), IsValid(W, Blackboard)));
    W.If(W.Pure(TEXT("IsVectorValueSet"), BoardClass, {{TEXT("self"), Blackboard}, {TEXT("KeyName"), CoverKey}}));
    W.Call(TEXT("Array_Add"), ArrayLib, {{TEXT("TargetArray"), W.Get(TEXT("Found"))},
                                         {TEXT("NewItem"), W.Pure(TEXT("GetValueAsVector"), BoardClass, {{TEXT("self"), Blackboard}, {TEXT("KeyName"), CoverKey}})}});
  });
  W.Join(TEXT("clf_return"));
  W.S.Link(W.Get(TEXT("Found")), TEXT("$clf_return.ResultingLocationSet"));
  Out->SetArrayField(TEXT("functions"), {Override(TEXT("clf"), TEXT("ProvideLocationsSet"), W.S, {Pin(TEXT("Found"), TEXT("Array:Vector"))})});
  return Out;
}
} // namespace McpTactics

// The planner's part of the soldier's recipe (its graphs: McpTacticsPlanGraphs.cpp).
namespace McpTactics::PlanGraph {
TArray<TSharedPtr<FJsonValue>> Variables(const FSpec &S) {
  using namespace McpRecipeSteps;
  using McpRecipeSteps::Num;
  using McpRecipeSteps::Variable;
  const TCHAR *const Category = TEXT("Tactics");
  TArray<TSharedPtr<FJsonValue>> Out;
  Out.Add(Variable(Vars::SquadName, TEXT("Name"), DefaultSquad, true, Category));
  Out.Add(Variable(Vars::Planning, TEXT("Bool"), S.bPlan ? TEXT("true") : TEXT("false"), true, Category));
  Out.Add(Variable(Vars::Overwatch, TEXT("Int"), FString::FromInt(S.Overwatch), true, Category));
  Out.Add(Variable(Vars::MaxBounders, TEXT("Int"), FString::FromInt(S.MaxBounders), true, Category));
  for (const TPair<const TCHAR *, double> &Each : TArray<TPair<const TCHAR *, double>>{{Vars::Engage, S.Engage}, {Vars::PlanPeriod, S.PlanPeriod},
                                                                                      {Vars::Arrive, S.Accept + ArriveSlack}, {Vars::Crouch, S.CrouchHeight},
                                                                                      {Vars::PeekHeight, S.PeekHeight}, {Vars::ThreatEye, S.ThreatEye}}) {
    Out.Add(Variable(Each.Key, TEXT("Double"), Num(Each.Value), true, Category));
  }
  Out.Add(Variable(Vars::Foe, TEXT("Object:/Script/Engine.Actor"), FString(), false, Category));
  Out.Add(Variable(Vars::Leader, TEXT("Object:/Script/Engine.Actor"), FString(), false, Category));
  Out.Add(Variable(Vars::Squad, TEXT("Array:Object:/Script/Engine.Pawn"), FString(), false, Category));
  Out.Add(Variable(Vars::Ignore, TEXT("Array:Object:/Script/Engine.Actor"), FString(), false, Category));
  for (const TCHAR *Name : {Vars::Hidden, Vars::Peek, Vars::Moving, Vars::Tasked, Vars::SavedTasked}) {
    Out.Add(Variable(Name, TEXT("Array:Bool"), FString(), false, Category));
  }
  for (const TCHAR *Name : {Vars::Now, Vars::Next, Vars::SavedNext}) {
    Out.Add(Variable(Name, TEXT("Array:Int"), FString(), false, Category));
  }
  Out.Add(Variable(Vars::Dist, TEXT("Array:Double"), FString(), false, Category));
  Out.Add(Variable(Vars::Ok, TEXT("Bool"), FString(), false, Category));
  Out.Add(Variable(Vars::Exposed, TEXT("Bool"), FString(), false, Category));
  Out.Add(Variable(Vars::Advancing, TEXT("Int"), FString(), false, Category));
  Out.Add(Variable(Vars::Best, TEXT("Int"), FString(), false, Category));
  Out.Add(Variable(Vars::BestDist, TEXT("Double"), FString(), false, Category));
  // The cover assignment: its spacing (the cover query's), its search budget and slice, and its working state.
  Out.Add(Variable(Vars::Spacing, TEXT("Double"), Num(S.Spacing), true, Category));
  Out.Add(Variable(Vars::Budget, TEXT("Int"), FString::FromInt(CoverBudget), true, Category));
  Out.Add(Variable(Vars::Slice, TEXT("Int"), FString::FromInt(CoverSlice), true, Category));
  Out.Add(Variable(Vars::For, TEXT("Array:Object:/Script/Engine.Pawn"), FString(), false, Category));
  Out.Add(Variable(Vars::Asks, TEXT("Array:Object:/Script/AIModule.EnvQueryInstanceBlueprintWrapper"), FString(), false, Category));
  Out.Add(Variable(Vars::At, TEXT("Array:Vector"), FString(), false, Category));
  for (const TCHAR *Name : {Vars::Owner, Vars::Options, Vars::First, Vars::Count, Vars::Order, Vars::Cursor, Vars::Picking, Vars::Pick}) {
    Out.Add(Variable(Name, TEXT("Array:Int"), FString(), false, Category));
  }
  for (const TCHAR *Name : {Vars::Cost, Vars::Least, Vars::CostAt}) {
    Out.Add(Variable(Name, TEXT("Array:Double"), FString(), false, Category));
  }
  for (const TCHAR *Name : {Vars::Pending, Vars::Depth, Vars::Nodes, Vars::Work, Vars::Soldiers, Vars::Slot}) {
    Out.Add(Variable(Name, TEXT("Int"), FString(), false, Category));
  }
  for (const TCHAR *Name : {Vars::Enter, Vars::Clear, Vars::Searching, Vars::Solving}) {
    Out.Add(Variable(Name, TEXT("Bool"), FString(), false, Category));
  }
  Out.Add(Variable(Vars::BestCost, TEXT("Double"), FString(), false, Category));
  // Suppressive fire.
  Out.Add(Variable(Vars::Burst, TEXT("Double"), Num(S.SuppressBurst), true, Category));
  Out.Add(Variable(Vars::Pause, TEXT("Double"), Num(S.SuppressPause), true, Category));
  Out.Add(Variable(Vars::CrouchInCover, TEXT("Bool"), S.bCrouchInCover ? TEXT("true") : TEXT("false"), true, Category));
  Out.Add(Variable(Vars::RestSpeed, TEXT("Double"), Num(S.RestSpeed), true, Category));
  Out.Add(Variable(Vars::OrderNow, TEXT("Int"), FString(), false, Category));
  for (const TCHAR *Name : {Vars::Suppressing, Vars::WasSuppressing, Vars::Firing, Vars::Crouching}) {
    Out.Add(Variable(Name, TEXT("Bool"), FString(), false, Category));
  }
  Out.Add(Variable(Vars::FireSince, TEXT("Double"), FString(), false, Category));
  return Out;
}

// Called before they are defined: the choices first, so that Watch and Decide can call them.
TArray<TSharedPtr<FJsonValue>> Functions(const FString &SoldierClass, bool bArmed, bool bCharacter) {
  using namespace McpRecipeSteps;
  using McpRecipeSteps::Function;
  return {Function(TEXT("pcf"), Nearest, {}, {}, false, NearestFunction()),     Function(TEXT("pff"), Farthest, {}, {}, false, FarthestFunction()),
          Function(TEXT("pwf"), Watch, {}, {}, false, WatchFunction()),         Function(TEXT("pdf"), Decide, {}, {}, false, DecideFunction()),
          Function(TEXT("pgf"), Gather, {}, {}, false, GatherFunction(SoldierClass)), Function(TEXT("pkf"), Command, {}, {}, false, CommandFunction()),
          Function(TEXT("ppf"), Plan, {}, {}, false, PlanFunction()),
          Function(TEXT("pqf"), Fits, {McpRecipeSteps::Pin(TEXT("Entry"), TEXT("Int"))}, {}, false, FitsFunction()),
          Function(TEXT("paf"), Prepare, {}, {}, false, PrepareFunction()),       Function(TEXT("psf"), Search, {}, {}, false, SearchFunction()),
          Function(TEXT("pzf"), FireAt, {McpRecipeSteps::Pin(TEXT("Now"), TEXT("Double"))}, {}, false, FireAtFunction(bArmed, bCharacter))};
}
} // namespace McpTactics::PlanGraph
