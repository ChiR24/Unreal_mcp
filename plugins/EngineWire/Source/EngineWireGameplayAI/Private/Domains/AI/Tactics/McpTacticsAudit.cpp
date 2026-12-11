// Copyright (c) 2025 EngineWire Contributors
// audit_squad_tactics: the compiled squad judged as it stands, on a scenario (where the squad stands, the threat).
// Rules: wiring (the query, tree, Blackboard, contexts and the soldier's BeginPlay are the ones the compile writes and
// point at each other); navigation (a nav mesh under every soldier); grid (the generated points sit on the grid around
// the soldier); conformance (each soldier in turn, its squadmates' claims on their Blackboards, runs the compiled query
// in the engine: every item that passes and its score, and the one item a single-result run picks, as the model
// computes them over the same points); assignment (the leader's own cover search, run on the soldiers' options and
// their path lengths, picks what the model's search picks at the same budget, here and on drawn squads); cover (each
// assigned point hidden from the threat's eye at crouch height); spacing (assigned points apart by the spacing); reach
// (a full nav path to each); capacity (the squad's best assignment, found exactly, covers every soldier, and the
// leader's covers as many); gap (the squad's total path within maxGap of the
// best); restored (probes and threat gone, the level's dirty flag as it was). The advance query is held to its model
// the same way (conformance), the planner by McpTacticsPlanAudit.cpp (planner, orders, recover, overwatch), and the
// suppressing soldier's trigger by McpTacticsFireAudit.cpp (fire).
#include "Domains/AI/Tactics/McpTacticsPlanGraphs.h"
#include "Domains/AI/Tactics/McpTacticsWorld.h"
#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/BridgeHelpers/Responses/McpRuleJudge.h"

#include "BehaviorTree/BehaviorTree.h"
#include "BehaviorTree/BlackboardData.h"
#include "Engine/Blueprint.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "EnvironmentQuery/EnvQuery.h"
#include "GameFramework/Pawn.h"
#include "NavigationSystem.h"

namespace McpTactics {
namespace {
TSharedPtr<FJsonValue> Vec(const FVector &V) {
  return MakeShared<FJsonValueArray>(TArray<TSharedPtr<FJsonValue>>{MakeShared<FJsonValueNumber>(V.X), MakeShared<FJsonValueNumber>(V.Y), MakeShared<FJsonValueNumber>(V.Z)});
}
int32 IndexAt(const TArray<FVector> &Points, const FVector &At) {
  return Points.IndexOfByPredicate([&](const FVector &P) { return FVector::Dist(P, At) < 1.0; });
}
bool Near(float A, float B) { return FMath::Abs(A - B) <= 1e-3f * FMath::Max(1.f, FMath::Abs(A)); }

void JudgeWiring(const UBlueprint &Soldier, const FAssets &A, const UClass *Threat, const UClass *Claims, FMcpRuleJudge &Judge) {
  Judge(TEXT("wiring"), Threat && Threat == A.Threat->GeneratedClass, TEXT("the query's threat context is not the squad's threat context"));
  Judge(TEXT("wiring"), Claims && Claims == A.Claims->GeneratedClass, TEXT("the query's claims context is not the squad's claims context"));
  for (const TPair<const UBlueprint *, const TCHAR *> &Each : {TPair<const UBlueprint *, const TCHAR *>(A.Threat, TEXT("ProvideSingleActor")),
                                                               TPair<const UBlueprint *, const TCHAR *>(A.Claims, TEXT("ProvideLocationsSet"))}) {
    const UFunction *Fn = Each.Key->GeneratedClass ? Each.Key->GeneratedClass->FindFunctionByName(Each.Value) : nullptr;
    Judge(TEXT("wiring"), Fn && Fn->GetOuter() == Each.Key->GeneratedClass, FString::Printf(TEXT("%s does not implement %s"), *Each.Key->GetName(), Each.Value));
  }
  Judge(TEXT("wiring"), A.Tree->BlackboardAsset == A.Blackboard, TEXT("the tree does not use the squad's Blackboard"));
  for (const TCHAR *Key : {CoverKey, ThreatKey}) {
    Judge(TEXT("wiring"), A.Blackboard->GetKeyID(Key) != FBlackboard::InvalidKey, FString::Printf(TEXT("the Blackboard has no %s"), Key));
  }
  Judge(TEXT("wiring"), McpBlueprintBehaviour::FindOwned(&Soldier, Tag).Num() > 0, TEXT("the soldier's BeginPlay does not run the tree"));
}
} // namespace

bool ReadProofCounts(const TSharedPtr<FJsonObject> &Payload, int32 &OutPlanStates, int32 &OutFireFrames, FString &OutWhy) {
  const double PlanStates = GetJsonNumberField(Payload, TEXT("planStates"), 200.0), FireFrames = GetJsonNumberField(Payload, TEXT("fireFrames"), 600.0);
  const auto Whole = [](double Value, double High) { return FMath::IsFinite(Value) && Value == FMath::RoundToDouble(Value) && Value >= 0.0 && Value <= High; };
  if (!Whole(PlanStates, 2000.0) || !Whole(FireFrames, 20000.0)) {
    OutWhy = TEXT("planStates is a whole number from 0 to 2000, and fireFrames from 0 to 20000.");
    return false;
  }
  OutPlanStates = static_cast<int32>(PlanStates);
  OutFireFrames = static_cast<int32>(FireFrames);
  return true;
}

TSharedPtr<FJsonObject> Audit(UWorld &World, UBlueprint &Soldier, const TSharedPtr<FJsonObject> &Payload, FString &OutWhy, FString &OutCode) {
  int32 PlanStates = 0, FireFrames = 0;
  if (!ReadProofCounts(Payload, PlanStates, FireFrames, OutWhy)) {
    OutCode = TEXT("INVALID_ARGUMENT");
    return nullptr;
  }
  FAssets A;
  UClass *Class = Soldier.GeneratedClass;
  if (!Class || !Assets(Soldier, false, A, OutWhy, OutCode)) {
    OutWhy = Class ? OutWhy : TEXT("The soldier Blueprint has no compiled class");
    return nullptr;
  }
  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
  FMcpRuleJudge Judge;
  FSpec Spec;
  UClass *ThreatContext = nullptr, *ClaimsContext = nullptr;
  FString Why;
  const bool bQuery = ReadQuery(*A.Query, Spec, ThreatContext, ClaimsContext, Why);
  Judge(TEXT("wiring"), bQuery, Why);
  FSpec Advance;
  UClass *AdvanceThreat = nullptr, *AdvanceClaims = nullptr;
  const bool bAdvance = ReadQuery(*A.Advance, Advance, AdvanceThreat, AdvanceClaims, Why) && Advance.bAdvanceQuery;
  Judge(TEXT("wiring"), bAdvance, Why.IsEmpty() ? FString::Printf(TEXT("%s has no threat distance score: it is not the advance query"), *A.Advance->GetName()) : Why);
  if (bQuery && bAdvance) {
    Spec.BoundMove = Advance.BoundMove;
    Spec.BoundMin = Advance.BoundMin;
    Spec.AdvanceCone = Advance.AdvanceCone;
    Spec.AdvanceWeight = Advance.AdvanceWeight;
    const FSpec Shared = AdvanceSpec(Spec);
    const bool bSame = Shared.GridHalf == Advance.GridHalf && Shared.Space == Advance.Space && Shared.MinThreat == Advance.MinThreat &&
                       Shared.MaxThreat == Advance.MaxThreat && Shared.Spacing == Advance.Spacing && Shared.CrouchHeight == Advance.CrouchHeight &&
                       Shared.PeekHeight == Advance.PeekHeight && Shared.ThreatEye == Advance.ThreatEye && Shared.MoveWeight == Advance.MoveWeight &&
                       Shared.FlankWeight == Advance.FlankWeight && Shared.PeekWeight == Advance.PeekWeight && AdvanceThreat == ThreatContext && AdvanceClaims == ClaimsContext;
    Judge(TEXT("wiring"), bSame, TEXT("the advance query's shared tests differ from the cover query's"));
  }
  Judge(TEXT("wiring"), ReadTree(*A.Tree, *A.Advance, Spec, Why), Why);
  Judge(TEXT("wiring"), A.Blackboard->GetKeyID(OrderKey) != FBlackboard::InvalidKey, FString::Printf(TEXT("the Blackboard has no %s"), OrderKey));
  FSpec Planner = Spec;
  const bool bPlanner = ReadPlanner(*Class, Planner);
  Judge(TEXT("planner"), bPlanner, TEXT("the soldier has no planner variables: compile_squad_tactics writes them"));
  Judge(TEXT("planner"), !bPlanner || (FMath::IsNearlyEqual(Planner.CrouchHeight, Spec.CrouchHeight, 1e-3) &&
                                FMath::IsNearlyEqual(Planner.PeekHeight, Spec.PeekHeight, 1e-3) && FMath::IsNearlyEqual(Planner.ThreatEye, Spec.ThreatEye, 1e-3)),
        TEXT("the soldier's planner measures at other heights than its cover query"));
  JudgeWiring(Soldier, A, ThreatContext, ClaimsContext, Judge);
  UNavigationSystemV1 *Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(&World);
  Judge(TEXT("navigation"), Nav && Nav->GetDefaultNavDataInstance(FNavigationSystem::DontCreate), TEXT("the level has no nav mesh: add a NavMeshBoundsVolume over the squad's ground"));
  UPackage *Package = World.PersistentLevel ? World.PersistentLevel->GetOutermost() : nullptr;
  const bool bWasDirty = Package && Package->IsDirty();
  FScene Scene(World, *A.Query, Spec);
  Scene.Advance = bAdvance ? A.Advance : nullptr;
  if (bQuery && !Stage(Scene, *Class, *A.Blackboard, Payload, OutWhy, OutCode)) {
    Unstage(Scene);
    return nullptr;
  }
  TArray<TSharedPtr<FJsonValue>> Rows;
  TArray<FVector> Claimed, Picks, Pool;
  TArray<bool> PoolPeek, PoolCovered;
  TArray<int32> Who;
  TArray<TSharedPtr<FJsonObject>> RowOf;
  TArray<TArray<int32>> Options; // per soldier, its covered points in reach (claims aside), as Pool indices
  int32 Items = 0, Peeks = 0;
  for (int32 M = 0; bQuery && M < Scene.Members.Num(); ++M) {
    TArray<FVector> Grid;
    for (const FFound &F : Run(Scene, M, EMode::All, true)) {
      Grid.Add(F.At);
    }
    Items += Grid.Num();
    Judge(TEXT("navigation"), Grid.Num() > 0, FString::Printf(TEXT("soldier %d stands off the nav mesh: its grid has no points"), M));
    const FVector Q = Scene.Members[M]->GetActorLocation();
    for (const FVector &P : Grid) {
      const FVector2D Steps = FVector2D(Q - P) / Spec.Space;
      const bool bOn = FMath::Abs(Steps.X - FMath::RoundToDouble(Steps.X)) * Spec.Space < 1 && FMath::Abs(Steps.Y - FMath::RoundToDouble(Steps.Y)) * Spec.Space < 1 &&
                       FMath::Abs(Q.X - P.X) <= Spec.GridHalf + 1 && FMath::Abs(Q.Y - P.Y) <= Spec.GridHalf + 1;
      Judge(TEXT("grid"), bOn, FString::Printf(TEXT("soldier %d: %s is off its grid"), M, *P.ToString()));
    }
    const TArray<FRaw> Raw = Raws(Scene, M, Grid, Claimed);
    const TArray<FScored> Model = Evaluate(Spec, Raw, EMode::All);
    const TArray<FFound> Engine = Run(Scene, M, EMode::All, false);
    bool bSame = Model.Num() == Engine.Num();
    for (int32 I = 0; bSame && I < Engine.Num(); ++I) {
      const int32 At = IndexAt(Grid, Engine[I].At);
      const FScored *Mine = Model.FindByPredicate([At](const FScored &S) { return S.Index == At; });
      bSame = Mine && Near(Mine->Score, Engine[I].Score);
    }
    Judge(TEXT("conformance"), bSame, FString::Printf(TEXT("soldier %d: the engine passes %d points, the model %d, or their scores differ"), M, Engine.Num(), Model.Num()));
    if (Scene.Advance) {
      const TArray<FScored> Ahead = Evaluate(AdvanceSpec(Spec), Raw, EMode::All);
      const TArray<FFound> Ran = Run(Scene, M, EMode::All, false, true);
      bool bAhead = Ahead.Num() == Ran.Num();
      for (int32 I = 0; bAhead && I < Ran.Num(); ++I) {
        const int32 At = IndexAt(Grid, Ran[I].At);
        const FScored *Mine = Ahead.FindByPredicate([At](const FScored &S) { return S.Index == At; });
        bAhead = Mine && Near(Mine->Score, Ran[I].Score);
      }
      Judge(TEXT("conformance"), bAhead, FString::Printf(TEXT("soldier %d: the advance query passes %d points, the model %d, or their scores differ"), M, Ran.Num(), Ahead.Num()));
    }
    const TArray<FScored> Best = Evaluate(Spec, Raw, EMode::Single);
    const TArray<FFound> Pick = Run(Scene, M, EMode::Single, false);
    const int32 PickAt = Pick.Num() == 1 ? IndexAt(Grid, Pick[0].At) : INDEX_NONE;
    const bool bPickSame = Best.Num() == Pick.Num() && (Pick.Num() == 0 || (PickAt != INDEX_NONE && Passes(Spec, Raw[PickAt], true) && Near(Best[0].Score, Pick[0].Score)));
    Judge(TEXT("conformance"), bPickSame,
          FString::Printf(TEXT("soldier %d: the engine picks %s (score %g, grid index %d, passes %d), the model's best scores %g at %s"), M,
                          Pick.Num() ? *Pick[0].At.ToString() : TEXT("nothing"), Pick.Num() ? Pick[0].Score : 0.f, PickAt,
                          PickAt != INDEX_NONE && Passes(Spec, Raw[PickAt], true), Best.Num() ? Best[0].Score : 0.f, Best.Num() ? *Raw[Best[0].Index].At.ToString() : TEXT("-")));
    for (int32 I = 0; I < Raw.Num(); ++I) {
      if (Passes(Spec, Raw[I], false)) {
        int32 P = IndexAt(Pool, Raw[I].At);
        if (P == INDEX_NONE) {
          P = Pool.Add(Raw[I].At);
          PoolPeek.Add(Raw[I].bPeek);
          PoolCovered.Add(Raw[I].bCovered);
        }
        Options.SetNum(M + 1);
        Options[M].Add(P);
      }
    }
    Options.SetNum(M + 1);
    const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
    Row->SetNumberField(TEXT("soldier"), M);
    Row->SetNumberField(TEXT("points"), Grid.Num());
    Row->SetNumberField(TEXT("passing"), Engine.Num());
    // The query's own pick claims the point for the next soldier's run, as the claims context reads claims.
    if (PickAt != INDEX_NONE) {
      Claim(Scene, M, &Grid[PickAt]);
      Claimed.Add(Grid[PickAt]);
    }
    Rows.Add(MakeShared<FJsonValueObject>(Row));
    RowOf.Add(Row);
  }
  // The squad's cover: what the leader's own search assigns over the soldiers' options (their path lengths), held to
  // the model's search at the same budget, and to the best found exactly.
  FSquad Squad;
  Squad.Points = Pool;
  Squad.Spacing = Spec.Spacing;
  for (int32 M = 0; M < Scene.Members.Num(); ++M) {
    TArray<double> &Row = Squad.Cost.Add_GetRef(TArray<double>());
    Row.Init(-1.0, Pool.Num());
    for (const int32 P : Options.IsValidIndex(M) ? Options[M] : TArray<int32>()) {
      Row[P] = PathLength(Scene, M, Pool[P]);
    }
  }
  const FAssignment Optimum = Assign(Squad, 2000000);
  FAssignment Own;
  if (bQuery && bPlanner && Scene.Members.Num() > 0) {
    JudgeAssign(*Scene.Members[0], Squad, Spec, Judge, *Out, Own);
  }
  for (int32 M = 0; M < Own.Pick.Num(); ++M) {
    const int32 P = Own.Pick[M];
    if (P != INDEX_NONE) {
      Picks.Add(Pool[P]);
      Who.Add(M);
      Peeks += PoolPeek[P] ? 1 : 0;
      Judge(TEXT("cover"), PoolCovered[P], FString::Printf(TEXT("soldier %d's cover is seen from the threat at crouch height"), M));
      RowOf[M]->SetField(TEXT("cover"), Vec(Pool[P]));
      RowOf[M]->SetBoolField(TEXT("peek"), PoolPeek[P]);
    }
  }
  double Taken = 0;
  for (int32 I = 0; I < Picks.Num(); ++I) {
    for (int32 J = I + 1; J < Picks.Num(); ++J) {
      Judge(TEXT("spacing"), FVector::Dist(Picks[I], Picks[J]) >= Spec.Spacing - 1, FString::Printf(TEXT("soldiers %d and %d take cover %.0f apart"), Who[I], Who[J], FVector::Dist(Picks[I], Picks[J])));
    }
    const double Length = PathLength(Scene, Who[I], Picks[I]);
    Judge(TEXT("reach"), Length >= 0, FString::Printf(TEXT("soldier %d has no full path to its cover"), Who[I]));
    Taken += FMath::Max(0.0, Length);
  }
  if (bQuery && Scene.Members.Num() > 0) {
    Judge(TEXT("capacity"), Optimum.Covered == Scene.Members.Num(), FString::Printf(TEXT("only %d of %d soldiers can take cover here at once"), Optimum.Covered, Scene.Members.Num()));
    Judge(TEXT("capacity"), Picks.Num() >= Optimum.Covered, FString::Printf(TEXT("the squad's own choices cover %d soldiers where %d can be"), Picks.Num(), Optimum.Covered));
  }
  const double MaxGap = GetJsonNumberField(Payload, TEXT("maxGap"), 1.5);
  const double Gap = Optimum.Total > 0 ? Taken / Optimum.Total : 1.0;
  if (Picks.Num() == Optimum.Covered && Optimum.Covered > 0) {
    Judge(TEXT("gap"), Gap <= MaxGap + 1e-9, FString::Printf(TEXT("the squad moves %.0f cm to cover where %.0f would do (%.2fx, more than %.2fx)"), Taken, Optimum.Total, Gap, MaxGap));
  }
  if (bQuery && bPlanner && Scene.Members.Num() > 0) {
    JudgePlan(Scene, Planner, PlanStates, Judge, *Out);
    JudgeFire(Scene, Planner, FireFrames, Judge, *Out);
  }
  Judge(TEXT("restored"), Unstage(Scene), TEXT("a probe or the threat was left in the level"));
  if (Package) {
    Package->SetDirtyFlag(bWasDirty);
  }
  Out->SetStringField(TEXT("verdict"), Judge.Failed() > 0 ? TEXT("fail") : Picks.Num() == 0 ? TEXT("inconclusive") : TEXT("pass"));
  Out->SetArrayField(TEXT("soldiers"), Rows);
  Out->SetNumberField(TEXT("points"), Items);
  Out->SetNumberField(TEXT("covered"), Picks.Num());
  Out->SetNumberField(TEXT("peeking"), Peeks);
  Out->SetNumberField(TEXT("pathTotal"), Taken);
  Out->SetNumberField(TEXT("bestPathTotal"), Optimum.Total);
  Out->SetNumberField(TEXT("gap"), Gap);
  Out->SetBoolField(TEXT("bestProved"), Optimum.bProved);
  Judge.WriteInto(Out, {TEXT("wiring"), TEXT("navigation"), TEXT("grid"), TEXT("conformance"), TEXT("cover"), TEXT("spacing"), TEXT("reach"), TEXT("assignment"),
                        TEXT("capacity"), TEXT("gap"), TEXT("planner"), TEXT("orders"), TEXT("recover"), TEXT("overwatch"), TEXT("fire"), TEXT("restored")});
  return Out;
}
} // namespace McpTactics
