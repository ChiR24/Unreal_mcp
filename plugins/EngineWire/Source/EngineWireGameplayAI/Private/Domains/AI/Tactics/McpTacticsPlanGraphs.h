// Copyright (c) 2025 EngineWire Contributors
// The squad planner's graphs on the soldier (McpTacticsPlanGraphs.cpp): its variable and function names, which the
// audit also drives, and each function's steps.
#pragma once

#include "Domains/AI/Tactics/McpTacticsPlan.h"
#include "Domains/BlueprintGraph/Behaviour/McpBPRecipeWriter.h"

#include "GameFramework/Pawn.h"

namespace McpTactics {
inline const TCHAR *const OrderKey = TEXT("TacticsOrder");
inline const TCHAR *const Helpers = TEXT("/Script/AIModule.AIBlueprintHelperLibrary");
inline const TCHAR *const BoardClass = TEXT("/Script/AIModule.BlackboardComponent");
// The soldier's planner variables: tunables (instance-editable) and the leader's working state.
namespace Vars {
inline const TCHAR *const Planning = TEXT("TacticsPlanning"), *const Overwatch = TEXT("TacticsOverwatch"), *const MaxBounders = TEXT("TacticsMaxBounders");
inline const TCHAR *const Engage = TEXT("TacticsEngageDistance"), *const PlanPeriod = TEXT("TacticsPlanPeriod"), *const Arrive = TEXT("TacticsArriveRadius");
inline const TCHAR *const Crouch = TEXT("TacticsCrouchHeight"), *const PeekHeight = TEXT("TacticsPeekHeight"), *const ThreatEye = TEXT("TacticsThreatEye");
inline const TCHAR *const Foe = TEXT("TacticsFoe"), *const Squad = TEXT("TacticsSquad"), *const Ignore = TEXT("TacticsIgnore");
inline const TCHAR *const Hidden = TEXT("TacticsHidden"), *const Peek = TEXT("TacticsPeeks"), *const Moving = TEXT("TacticsMoving"), *const Dist = TEXT("TacticsDistances");
inline const TCHAR *const Now = TEXT("TacticsNow"), *const Next = TEXT("TacticsNext"), *const Tasked = TEXT("TacticsTasked");
inline const TCHAR *const SavedNext = TEXT("TacticsSavedNext"), *const SavedTasked = TEXT("TacticsSavedTasked");
inline const TCHAR *const Ok = TEXT("TacticsOk"), *const Exposed = TEXT("TacticsExposed"), *const Advancing = TEXT("TacticsAdvancing");
inline const TCHAR *const Best = TEXT("TacticsBest"), *const BestDist = TEXT("TacticsBestDistance");
// The squad's cover assignment (McpTacticsCoverGraphs.cpp): the asks in flight, the options found (a point, whose, its
// path length), the search's state, and its answer.
inline const TCHAR *const Spacing = TEXT("TacticsSpacing"), *const Budget = TEXT("TacticsCoverBudget"), *const Slice = TEXT("TacticsCoverSlice");
inline const TCHAR *const For = TEXT("TacticsCoverFor"), *const Asks = TEXT("TacticsCoverAsks"), *const Pending = TEXT("TacticsCoverPending");
inline const TCHAR *const At = TEXT("TacticsCoverAt"), *const Owner = TEXT("TacticsCoverOwner"), *const Cost = TEXT("TacticsCoverCost");
inline const TCHAR *const Options = TEXT("TacticsCoverOptions"), *const First = TEXT("TacticsCoverFirst"), *const Count = TEXT("TacticsCoverCount");
inline const TCHAR *const Order = TEXT("TacticsCoverOrder"), *const Least = TEXT("TacticsCoverLeast"), *const Cursor = TEXT("TacticsCoverCursor");
inline const TCHAR *const CostAt = TEXT("TacticsCoverCostAt"), *const Picking = TEXT("TacticsCoverPicking"), *const Pick = TEXT("TacticsCoverPick");
inline const TCHAR *const BestCost = TEXT("TacticsCoverBestCost"), *const Depth = TEXT("TacticsCoverDepth"), *const Enter = TEXT("TacticsCoverEnter");
inline const TCHAR *const Clear = TEXT("TacticsCoverClear"), *const Searching = TEXT("TacticsCoverSearching"), *const Nodes = TEXT("TacticsCoverNodes");
inline const TCHAR *const Work = TEXT("TacticsCoverWork"), *const Solving = TEXT("TacticsCoverSolving"), *const Soldiers = TEXT("TacticsCoverSoldiers");
inline const TCHAR *const Slot = TEXT("TacticsCoverSlot"), *const Leader = TEXT("TacticsLeader");
// The squad a soldier belongs to (instance-editable): an actor tag it takes at BeginPlay, which its squadmates list by.
inline const TCHAR *const SquadName = TEXT("TacticsSquadName");
// Suppressive fire (McpTacticsFireGraphs.cpp): the burst and pause (instance-editable), and the trigger's state.
inline const TCHAR *const Burst = TEXT("TacticsSuppressBurst"), *const Pause = TEXT("TacticsSuppressPause");
inline const TCHAR *const Suppressing = TEXT("TacticsSuppressing"), *const WasSuppressing = TEXT("TacticsWasSuppressing");
inline const TCHAR *const FireSince = TEXT("TacticsFireSince"), *const Firing = TEXT("TacticsFiring");
// The pose (McpTacticsFireGraphs.cpp): crouching behind cover, standing to fire (instance-editable), the order this
// frame and whether the soldier crouches.
inline const TCHAR *const CrouchInCover = TEXT("TacticsCrouchInCover"), *const RestSpeed = TEXT("TacticsRestSpeed");
inline const TCHAR *const OrderNow = TEXT("TacticsOrderNow"), *const Crouching = TEXT("TacticsCrouching");
} // namespace Vars
// The weapon's trigger (compile_weapon_handling's WeaponFireDown), held by a suppressing soldier that has one.
inline const TCHAR *const WeaponTrigger = TEXT("WeaponFireDown");

// The cover search's node budget (nodes past it end the search with the best found so far, as Assign's budget) and the
// steps it takes in one frame.
inline constexpr int32 CoverBudget = 200000;
inline constexpr int32 CoverSlice = 4000;
// The squad a soldier is in unless its TacticsSquadName names another.
inline const TCHAR *const DefaultSquad = TEXT("Squad");

namespace PlanGraph {
using McpRecipeSteps::ArrayLib;
using McpRecipeSteps::FSteps;
using McpRecipeSteps::FWriter;
using McpRecipeSteps::MathLib;
using McpRecipeSteps::StaticsLib;
using McpRecipeSteps::SystemLib;

inline const TCHAR *const Gather = TEXT("TacticsGather"), *const Nearest = TEXT("TacticsNearest"), *const Farthest = TEXT("TacticsFarthest");
inline const TCHAR *const Watch = TEXT("TacticsWatch"), *const Decide = TEXT("TacticsDecide"), *const Command = TEXT("TacticsCommand");
inline const TCHAR *const Plan = TEXT("TacticsPlan");
inline const TCHAR *const FireAt = TEXT("TacticsFireAt");
inline const TCHAR *const Fits = TEXT("TacticsCoverFits"), *const Prepare = TEXT("TacticsCoverPrepare"), *const Search = TEXT("TacticsCoverSearch");
inline const TCHAR *const Found = TEXT("TacticsCoverFound"), *const Solve = TEXT("TacticsCoverSolve");
inline const TCHAR *const PawnClass = TEXT("/Script/Engine.Pawn");

// The soldiers of Class in this soldier's squad: those tagged with its squad name. Returns the actors pin.
inline FString ListSquad(FWriter &W, const FString &SoldierClass) {
  const FString All = W.Call(TEXT("GetAllActorsOfClassWithTag"), StaticsLib, {{TEXT("ActorClass"), SoldierClass}, {TEXT("Tag"), W.Get(Vars::SquadName)}});
  return FWriter::PinOf(All, TEXT("OutActors"));
}

// Small graph pieces both graph files use.
inline FString Not(FWriter &W, const FString &A) { return W.Pure(TEXT("Not_PreBool"), MathLib, {{TEXT("A"), A}}); }
inline FString And(FWriter &W, const FString &A, const FString &B) { return W.Op(TEXT("BooleanAND"), A, B); }
inline FString Or(FWriter &W, const FString &A, const FString &B) { return W.Op(TEXT("BooleanOR"), A, B); }
inline FString IsValid(FWriter &W, const FString &Object) { return W.Pure(TEXT("IsValid"), SystemLib, {{TEXT("Object"), Object}}); }
inline FString IntIs(FWriter &W, const FString &A, const FString &B) { return W.Op(TEXT("EqualEqual_IntInt"), A, B); }
inline FString IndexOf(const FString &Element) { return Element.Replace(TEXT("Array Element"), TEXT("Array Index")); }
inline FString Board(FWriter &W, const FString &Of) { return W.Pure(TEXT("GetBlackboard"), Helpers, {{TEXT("Target"), Of}}); }
// An array function's item pin is a wildcard that takes no literal: a literal goes in through a typed literal node.
FString Typed(FWriter &W, const FString &Item);
void Put(FWriter &W, const TCHAR *Array, const FString &Index, const FString &Item);
void Append(FWriter &W, const TCHAR *Array, const FString &Item);
void Clear(FWriter &W, const TCHAR *Array);
// A ForLoop from First to Last: Body writes the body from the index pin; the flow goes on from Completed.
void For(FWriter &W, const FString &First, const FString &Last, TFunctionRef<void(const FString &Index)> Body);
// A WhileLoop on Condition (a pure pin, read again before each round): the flow goes on from Completed.
void While(FWriter &W, const FString &Condition, TFunctionRef<void()> Body);

// A pure Cast of Object to a Pawn; its result pin.
inline FString CastToPawn(FWriter &W, const FString &Object) {
  const FString Id = W.Id();
  const TSharedPtr<FJsonObject> Step = W.S.Node(Id, TEXT("Cast"));
  Step->SetStringField(TEXT("targetClass"), PawnClass);
  Step->SetBoolField(TEXT("pure"), true);
  W.S.Link(Object, FWriter::PinOf(Id, TEXT("Object")));
  return FWriter::PinOf(Id, TEXT("AsPawn"));
}

FSteps GatherFunction(const FString &SoldierClass);
FSteps NearestFunction();
FSteps FarthestFunction();
FSteps WatchFunction();
FSteps DecideFunction();
FSteps CommandFunction();
FSteps PlanFunction();
// The cover assignment's functions (McpTacticsCoverGraphs.cpp).
FSteps FitsFunction();
FSteps PrepareFunction();
FSteps SearchFunction();
// On BeginPlay: the plan timer (the leader plans each period); with planning off the soldier orders itself to cover
// for good and the leader only gathers. Each period the leader then asks cover for the soldiers ordered to it that
// have none (CoverAsk, in the event graph: the engine query's answers come back as events).
void Start(FWriter &W, const FString &SoldierClass, const FString &CoverQuery);
void CoverAsk(FWriter &W, const FString &CoverQuery);
// Suppressive fire (McpTacticsFireGraphs.cpp). TacticsFireAt(Now): FireStep on the soldier's own order, onto
// TacticsFiring and, when the soldier is armed (it has the weapon's trigger), the trigger. FireTimer: on BeginPlay, a
// looping timer at the weapon's step that runs it at the game's time.
// A Character soldier (bCharacter) also crouches or stands by CrouchStep: Crouch and UnCrouch, onto TacticsCrouching.
FSteps FireAtFunction(bool bArmed, bool bCharacter);
void FireTimer(FWriter &W);
// The variables and functions the soldier's recipe adds (bArmed: the soldier has the weapon's trigger).
TArray<TSharedPtr<FJsonValue>> Variables(const FSpec &Spec);
TArray<TSharedPtr<FJsonValue>> Functions(const FString &SoldierClass, bool bArmed, bool bCharacter);
} // namespace PlanGraph

// The audit's drive of a soldier's planner graphs (on a probe in the editor world).
// TacticsDecide on State; false when the soldier has no planner. The orders it gives into OutOrders.
bool CallDecide(AActor &Soldier, const FSquadState &State, TArray<int32> &OutOrders);
// TacticsGather: the squad it measured (its pawns and their state); false when the soldier has no planner.
bool CallGather(AActor &Soldier, TArray<APawn *> &OutSquad, FSquadState &OutState, AActor *&OutFoe);
// The soldier's own cover search (TacticsCoverPrepare, then TacticsCoverSearch until it ends) on Squad at Budget
// nodes; false when the soldier has none or it did not end.
bool CallAssign(AActor &Soldier, const FSquad &Squad, int32 Budget, FAssignment &Out);
// TacticsFireAt at Now: TacticsFiring and the trigger it leaves (bTrigger false when the soldier has none); false when
// the soldier has no TacticsFireAt.
bool CallFireAt(AActor &Soldier, double Now, bool &bOutFiring, bool &bOutTrigger, bool &bOutArmed);
// After CallFireAt: TacticsCrouching, and whether the Character's movement wants to crouch (false for a Pawn).
bool ReadCrouch(AActor &Soldier, bool &bOutCrouching, bool &bOutWants);
} // namespace McpTactics
