// Copyright (c) 2025 EngineWire Contributors
// The audit's scene in the editor world: probes of the soldier class at the squad's points, each with a Blackboard
// of the squad's asset, and the threat; the tests' raw values measured on the level's collision as the engine's tests
// measure them; and the compiled query run by the world's EQS manager.
#pragma once

#include "Domains/AI/Tactics/McpTactics.h"

class APawn;
class UBlackboardData;
struct FMcpRuleJudge;

namespace McpTactics {
struct FScene {
  UWorld &World;
  UEnvQuery &Query;
  UEnvQuery *Advance = nullptr; // the advance query, run by Run with bAdvance
  FSpec Spec;
  AActor *Threat = nullptr;
  TArray<APawn *> Members;
  TArray<AActor *> Spawned; // destroyed by Unstage
  UEnvQuery *Bare = nullptr; // the query's grid with no tests: what it generates

  FScene(UWorld &InWorld, UEnvQuery &InQuery, const FSpec &InSpec) : World(InWorld), Query(InQuery), Spec(InSpec) {}
};

// Places the squad (Payload squad: feet points) and the threat (Payload threat: an actor's name or label, or a feet
// point with threatYaw); false with OutWhy and OutCode.
bool Stage(FScene &Scene, UClass &Soldier, UBlackboardData &Blackboard, const TSharedPtr<FJsonObject> &Payload, FString &OutWhy, FString &OutCode);
// Removes what Stage placed; true when all of it is gone.
bool Unstage(FScene &Scene);

// The raw test values of Points for Member, with the other soldiers' Claims.
TArray<FRaw> Raws(const FScene &Scene, int32 Member, const TArray<FVector> &Points, const TArray<FVector> &Claims);

struct FFound {
  FVector At = FVector::ZeroVector;
  float Score = 0;
};
// The compiled query run for Member (the grid alone when bBare, the advance query when bAdvance); empty when it found
// nothing.
TArray<FFound> Run(FScene &Scene, int32 Member, EMode Mode, bool bBare, bool bAdvance = false);
// Member's claimed cover on its Blackboard, or none.
void Claim(FScene &Scene, int32 Member, const FVector *At);
// The nav path length from Member to To, or -1 when no full path.
double PathLength(const FScene &Scene, int32 Member, const FVector &To);

// The planner's tunables as the soldier class holds them, into Out; false when it has no planner variables.
bool ReadPlanner(const UClass &Class, FSpec &Out);
// The planner rules on the staged squad (McpTacticsPlanAudit.cpp): planner, orders, recover and overwatch, with
// States seeded squads; the plan and its counts into Out.
void JudgePlan(FScene &Scene, const FSpec &Spec, int32 States, FMcpRuleJudge &Judge, FJsonObject &Out);
// The fire rule (McpTacticsFireAudit.cpp): the first probe's TacticsFireAt against FireStep over Frames drawn frames.
void JudgeFire(FScene &Scene, const FSpec &Spec, int32 Frames, FMcpRuleJudge &Judge, FJsonObject &Out);
// The leader's cover search (its graphs) against Assign at the soldier's budget, on the staged squad (its answer into
// Own) and on drawn squads; rule assignment.
void JudgeAssign(APawn &Leader, const FSquad &Squad, const FSpec &Spec, FMcpRuleJudge &Judge, FJsonObject &Out, FAssignment &Own);
} // namespace McpTactics
