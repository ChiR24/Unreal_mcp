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
} // namespace Vars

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
inline const TCHAR *const PawnClass = TEXT("/Script/Engine.Pawn");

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
// On BeginPlay: with planning on, the plan timer (the leader plans each period); off, the soldier orders itself to
// cover for good, so its tree seeks cover on its own.
void Start(FWriter &W, const FString &SoldierClass);
// The variables and functions the soldier's recipe adds.
TArray<TSharedPtr<FJsonValue>> Variables(const FSpec &Spec);
TArray<TSharedPtr<FJsonValue>> Functions(const FString &SoldierClass);
} // namespace PlanGraph

// The audit's drive of a soldier's planner graphs (on a probe in the editor world).
// TacticsDecide on State; false when the soldier has no planner. The orders it gives into OutOrders.
bool CallDecide(AActor &Soldier, const FSquadState &State, TArray<int32> &OutOrders);
// TacticsGather: the squad it measured (its pawns and their state); false when the soldier has no planner.
bool CallGather(AActor &Soldier, TArray<APawn *> &OutSquad, FSquadState &OutState, AActor *&OutFoe);
} // namespace McpTactics
