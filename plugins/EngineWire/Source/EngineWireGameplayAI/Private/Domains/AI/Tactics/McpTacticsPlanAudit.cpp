// Copyright (c) 2025 EngineWire Contributors
// audit_squad_tactics's planner rules, on the staged squad:
// - planner: the soldier carries the planner's variables and functions, and its TacticsGather, run by the first probe,
//   measures every soldier as the model does (hidden and peeking by the same traces, distance, order, on its way);
// - orders: TacticsDecide answers as the HTN planner on seeded squads (sizes 1 to 6, every fact drawn) and on the
//   squad as gathered;
// - recover: every free soldier seen at crouch height is ordered to cover;
// - overwatch: a soldier is sent to advance only while overwatch squadmates in cover, who see the threat, suppress it.
#include "Domains/AI/Tactics/McpTacticsPlanGraphs.h"
#include "Domains/AI/Tactics/McpTacticsWorld.h"
#include "Foundation/BridgeHelpers/Responses/McpRuleJudge.h"

#include "BehaviorTree/BlackboardComponent.h"
#include "Blueprint/AIBlueprintHelperLibrary.h"
#include "Engine/World.h"
#include "Math/RandomStream.h"

namespace McpTactics {
namespace {
FString Orders(const TArray<int32> &Of) {
  TArray<FString> Names;
  for (const int32 O : Of) {
    Names.Add(OrderName(O));
  }
  return FString::Join(Names, TEXT(","));
}

// The facts of one soldier as the model measures them.
void Measure(const FScene &Scene, const FSpec &Spec, const AActor &Foe, APawn &Soldier, FSquadState &Out) {
  const FVector Feet = Soldier.GetNavAgentLocation();
  const FVector Eye = Foe.GetActorLocation() + FVector(0, 0, Spec.ThreatEye);
  FCollisionQueryParams Params(SCENE_QUERY_STAT(TacticsGather), false);
  Params.AddIgnoredActor(&Foe);
  Params.AddIgnoredActor(&Soldier);
  Out.Hidden.Add(Scene.World.LineTraceTestByChannel(Eye, Feet + FVector(0, 0, Spec.CrouchHeight), ECC_Visibility, Params));
  Out.Peek.Add(!Scene.World.LineTraceTestByChannel(Eye, Feet + FVector(0, 0, Spec.PeekHeight), ECC_Visibility, Params));
  const UBlackboardComponent *Board = UAIBlueprintHelperLibrary::GetBlackboard(&Soldier);
  const int32 Now = Board ? Board->GetValueAsInt(OrderKey) : 0;
  const bool bMoves = Now == int32(EOrder::Cover) || Now == int32(EOrder::Advance);
  const bool bSet = Board && Board->IsVectorValueSet(CoverKey);
  Out.Moving.Add(bMoves && bSet && FVector::Dist2D(Feet, Board->GetValueAsVector(CoverKey)) > Spec.Accept + ArriveSlack);
  Out.Dist.Add(FVector::Distance(Feet, Foe.GetActorLocation()));
  Out.Now.Add(Now);
}

// The domain's two properties of an answer.
void JudgeProperties(const FSpec &Spec, const FSquadState &S, const TArray<int32> &Got, const FString &Where, FMcpRuleJudge &Judge) {
  if (Got.Num() != S.Num()) {
    return;
  }
  bool bSent = false;
  int32 Watching = 0;
  for (int32 I = 0; I < S.Num(); ++I) {
    if (!S.Moving[I] && !S.Hidden[I]) {
      Judge(TEXT("recover"), Got[I] == int32(EOrder::Cover), FString::Printf(TEXT("%s: soldier %d is seen and free, but ordered to %s"), *Where, I, OrderName(Got[I])));
    }
    bSent = bSent || (Got[I] == int32(EOrder::Advance) && !S.Moving[I]);
    Watching += Got[I] == int32(EOrder::Suppress) && !S.Moving[I] && S.Hidden[I] && S.Peek[I] ? 1 : 0;
  }
  if (bSent) {
    Judge(TEXT("overwatch"), Watching >= Spec.Overwatch,
          FString::Printf(TEXT("%s: a soldier is sent to advance with %d squadmates suppressing, fewer than %d"), *Where, Watching, Spec.Overwatch));
  }
}
} // namespace

bool ReadPlanner(const UClass &Class, FSpec &Out) {
  const McpRecipeSteps::FVars V(Class, Class.GetDefaultObject());
  double Arrive = 0;
  const bool bRead = V.Scalar(Vars::Planning, Out.bPlan) && V.Scalar(Vars::Overwatch, Out.Overwatch) && V.Scalar(Vars::MaxBounders, Out.MaxBounders) &&
                     V.Scalar(Vars::Engage, Out.Engage) && V.Scalar(Vars::PlanPeriod, Out.PlanPeriod) && V.Scalar(Vars::Arrive, Arrive) &&
                     V.Scalar(Vars::Crouch, Out.CrouchHeight) && V.Scalar(Vars::PeekHeight, Out.PeekHeight) && V.Scalar(Vars::ThreatEye, Out.ThreatEye);
  Out.Accept = Arrive - ArriveSlack;
  return bRead;
}

void JudgePlan(FScene &Scene, const FSpec &Spec, int32 States, FMcpRuleJudge &Judge, FJsonObject &Out) {
  APawn &Leader = *Scene.Members[0];
  for (const TCHAR *Fn : {PlanGraph::Gather, PlanGraph::Nearest, PlanGraph::Farthest, PlanGraph::Watch, PlanGraph::Decide, PlanGraph::Command, PlanGraph::Plan}) {
    Judge(TEXT("planner"), Leader.FindFunction(Fn) != nullptr, FString::Printf(TEXT("the soldier has no %s"), Fn));
  }
  FRandomStream Rng(5309);
  int32 Agreed = 0;
  for (int32 J = 0; J < States; ++J) {
    FSquadState S;
    const int32 N = 1 + Rng.RandHelper(6);
    for (int32 I = 0; I < N; ++I) {
      const bool bMoving = Rng.FRand() < 0.25f;
      S.Hidden.Add(Rng.FRand() < 0.7f);
      S.Peek.Add(Rng.FRand() < 0.5f);
      S.Moving.Add(bMoving);
      S.Dist.Add(FMath::Max(1.0, Spec.Engage) * Rng.FRandRange(0.3f, 2.0f));
      S.Now.Add(bMoving ? (Rng.FRand() < 0.5f ? int32(EOrder::Cover) : int32(EOrder::Advance)) : Rng.RandHelper(4));
    }
    const FPlan Model = Plan(Spec, S);
    TArray<int32> Got;
    const bool bSame = CallDecide(Leader, S, Got) && Got == Model.Orders;
    Agreed += bSame ? 1 : 0;
    Judge(TEXT("orders"), bSame, FString::Printf(TEXT("seeded squad %d: TacticsDecide orders [%s], the planner [%s] by %s"), J, *Orders(Got), *Orders(Model.Orders),
                                                 *FString::Join(Model.Chosen, TEXT(" "))));
    JudgeProperties(Spec, S, Got, FString::Printf(TEXT("seeded squad %d"), J), Judge);
  }
  Out.SetNumberField(TEXT("planStates"), States);
  Out.SetNumberField(TEXT("planAgreed"), Agreed);

  // The staged squad, gathered by the first probe with the threat as its TacticsThreat.
  if (const FObjectPropertyBase *Threat = CastField<FObjectPropertyBase>(Leader.GetClass()->FindPropertyByName(ThreatKey))) {
    Threat->SetObjectPropertyValue_InContainer(&Leader, Scene.Threat);
  }
  TArray<APawn *> Squad;
  FSquadState Gathered, Measured;
  AActor *Foe = nullptr;
  const bool bGathered = CallGather(Leader, Squad, Gathered, Foe) && Gathered.Valid() && Gathered.Num() == Squad.Num();
  Judge(TEXT("planner"), bGathered && Foe == Scene.Threat, TEXT("TacticsGather did not gather the squad against its TacticsThreat"));
  for (APawn *Member : Scene.Members) {
    Judge(TEXT("planner"), Squad.Contains(Member), FString::Printf(TEXT("TacticsGather left out %s"), *Member->GetName()));
  }
  for (int32 I = 0; bGathered && Foe && I < Squad.Num(); ++I) {
    if (!Squad[I]) {
      continue;
    }
    Measure(Scene, Spec, *Foe, *Squad[I], Measured);
    const int32 M = Measured.Num() - 1;
    const bool bSame = Measured.Hidden[M] == Gathered.Hidden[I] && Measured.Peek[M] == Gathered.Peek[I] && Measured.Moving[M] == Gathered.Moving[I] &&
                       Measured.Now[M] == Gathered.Now[I] && FMath::IsNearlyEqual(Measured.Dist[M], Gathered.Dist[I], 1e-6 * FMath::Max(1.0, Measured.Dist[M]));
    Judge(TEXT("planner"), bSame,
          FString::Printf(TEXT("%s: the graph gathers hidden %d peek %d moving %d at %.3f, the model %d %d %d at %.3f"), *Squad[I]->GetName(), Gathered.Hidden[I],
                          Gathered.Peek[I], Gathered.Moving[I], Gathered.Dist[I], Measured.Hidden[M], Measured.Peek[M], Measured.Moving[M], Measured.Dist[M]));
  }
  const FPlan Model = Plan(Spec, Gathered);
  TArray<int32> Got;
  const bool bDecided = bGathered && CallDecide(Leader, Gathered, Got);
  Judge(TEXT("orders"), bDecided && Got == Model.Orders,
        FString::Printf(TEXT("the staged squad: TacticsDecide orders [%s], the planner [%s]"), *Orders(Got), *Orders(Model.Orders)));
  JudgeProperties(Spec, Gathered, Got, TEXT("the staged squad"), Judge);
  TArray<TSharedPtr<FJsonValue>> Rows, Methods;
  for (int32 I = 0; bDecided && I < Squad.Num(); ++I) {
    const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
    Row->SetNumberField(TEXT("soldier"), Scene.Members.IndexOfByKey(Squad[I]));
    Row->SetStringField(TEXT("actor"), Squad[I] ? Squad[I]->GetName() : FString());
    Row->SetStringField(TEXT("order"), OrderName(Got.IsValidIndex(I) ? Got[I] : 0));
    Row->SetBoolField(TEXT("hidden"), Gathered.Hidden[I]);
    Row->SetBoolField(TEXT("peek"), Gathered.Peek[I]);
    Row->SetNumberField(TEXT("distance"), Gathered.Dist[I]);
    Rows.Add(MakeShared<FJsonValueObject>(Row));
  }
  for (const FString &Each : Model.Chosen) {
    Methods.Add(MakeShared<FJsonValueString>(Each));
  }
  const TSharedPtr<FJsonObject> PlanOut = MakeShared<FJsonObject>();
  PlanOut->SetBoolField(TEXT("planner"), Spec.bPlan);
  PlanOut->SetArrayField(TEXT("orders"), Rows);
  PlanOut->SetArrayField(TEXT("methods"), Methods);
  PlanOut->SetNumberField(TEXT("backtracks"), Model.Backtracks);
  Out.SetObjectField(TEXT("plan"), PlanOut);
}
} // namespace McpTactics
