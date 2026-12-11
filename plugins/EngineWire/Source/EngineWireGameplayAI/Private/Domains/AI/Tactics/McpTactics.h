// Copyright (c) 2025 EngineWire Contributors
// manage_ai compile_squad_tactics / audit_squad_tactics: a squad that takes cover from a threat, written as the
// engine's own tactical stack. A Character Blueprint runs a Behavior Tree that asks an EQS query for cover, claims it
// on its Blackboard, moves there and holds. The query rates points on a grid around the soldier: filters keep points
// in reach, at a fighting range from the threat, clear of squadmates' claimed cover and hidden from the threat's eye at
// crouch height; scores prefer a short move, a spot that sees the threat when standing up, and a flank (off the
// threat's facing). Two EQS context Blueprints give the threat (the Blackboard's TacticsThreat, else the player) and
// the squad's claims (every other soldier's TacticsCover).
//
// The model below is the query as the engine runs it (EnvQueryInstance, EnvQueryTest::NormalizeItemScores), test by
// test, so the audit can hold the compiled asset to it item by item; and the squad's best assignment, found exactly.
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

class AActor;
class UBehaviorTree;
class UBlackboardData;
class UBlueprint;
class UEnvQuery;
class UWorld;

namespace McpTactics {
struct FSpec {
  double GridHalf = 1200;   // the grid's half width around the soldier (SimpleGrid GridSize)
  double Space = 150;       // between grid points
  double MaxMove = 1500;    // farthest straight-line move to cover
  double MinThreat = 400;   // cover no closer to the threat than this
  double MaxThreat = 3000;  // and no farther (the squad's fighting range)
  double Spacing = 250;     // least distance to a squadmate's claimed cover
  double CrouchHeight = 60; // above the point: the eye that must be hidden
  double PeekHeight = 150;  // above the point: the eye that should see the threat when standing
  double ThreatEye = 60;    // above the threat actor's location
  double MoveWeight = 1.0;
  double PeekWeight = 0.6;
  double FlankWeight = 0.4;
  double Hold = 3.0;        // seconds in cover before choosing again
  double HoldJitter = 1.0;  // random deviation of the hold (and of the first wait), so the squad does not choose at once
  double Accept = 50;       // MoveTo's acceptable radius
  // The squad's planner (McpTacticsPlan.h) and the advance query it sends a bounding soldier with.
  bool bPlan = true;
  int32 Overwatch = 1;      // squadmates in cover suppressing the threat while one advances
  int32 MaxBounders = 1;    // soldiers advancing at once
  double Engage = 1500;     // a soldier farther than this from the threat advances
  double BoundMove = 600;   // farthest straight-line move of one advance (the advance query's reach)
  double BoundMin = 300;    // and its least: an advance gains ground
  double AdvanceCone = 0.5; // cosine: an advance heads within 60 degrees of the line to the threat (2D)
  double AdvanceWeight = 1; // the advance query's pull toward the threat
  double PlanPeriod = 1;    // seconds between the leader's plans
  // A soldier ordered to suppress fires at the threat in bursts: Burst seconds on the trigger, Pause off, from the moment
  // the order comes (the soldier's weapon, when it has one, takes the trigger; McpTacticsFireGraphs.cpp).
  double SuppressBurst = 0.6;
  double SuppressPause = 0.9;
  // A Character soldier at rest under an order (cover, advance, suppress) crouches behind its cover, and stands to fire:
  // it peeks over the cover for each burst and drops back for the pause (CrouchStep). At rest: slower than RestSpeed.
  bool bCrouchInCover = true;
  double RestSpeed = 20;
  bool bAdvanceQuery = false; // this spec describes the advance query (AdvanceSpec)
};
// The advance query's spec: the cover query's, from minBoundMove to boundMove away and toward the threat (within the
// advance cone), with a score for closing on the threat.
FSpec AdvanceSpec(const FSpec &Spec);
// A soldier this near its cover (2D, cm) beyond acceptRadius has reached it: MoveTo stops within the radius plus the
// agent's own.
inline constexpr double ArriveSlack = 100;

// One grid point as the tests see it.
struct FRaw {
  FVector At = FVector::ZeroVector;
  bool bCovered = false;     // the line from the threat's eye to the crouch eye is blocked
  bool bPeek = false;        // the line to the standing eye is clear
  float Move = 0;            // straight-line distance from the soldier
  float Threat = 0;          // from the threat
  float Dot = 0;             // threat's facing against the line to the point, in 2D
  float Forward = 0;         // the line from the soldier to the point against the line from it to the threat, in 2D
  TArray<float> Claims;      // distance to each squadmate's claim
};

enum class EMode { All, Single };

struct FScored {
  int32 Index = INDEX_NONE;
  float Score = 0;
};

// The query's answer over Items as the engine computes it. All: every item passing every filter with its final
// normalized score, best first (ties in any order). Single: the one item the engine picks (the best score over the
// cheap filters whose cover holds), or none.
TArray<FScored> Evaluate(const FSpec &Spec, const TArray<FRaw> &Items, EMode Mode);
// The cheap filters (reach, range, claims) and cover, without scoring.
bool Passes(const FSpec &Spec, const FRaw &Item, bool bWithClaims);

// The squad's best cover: one point per soldier, pairwise at least Spacing apart, least total path. Cost[m][p] < 0 when
// soldier m cannot take point p. Soldiers left without cover count Penalty each, so the answer covers the most soldiers
// first and then moves least.
struct FSquad {
  TArray<FVector> Points;
  TArray<TArray<double>> Cost;
  double Spacing = 0;
};
struct FAssignment {
  TArray<int32> Pick;   // per soldier, a point index or INDEX_NONE
  int32 Covered = 0;
  double Total = 0;     // path length of the covered soldiers
  bool bProved = false; // the search finished inside its budget: no assignment is better
  int64 Nodes = 0;
};
FAssignment Assign(const FSquad &Squad, int64 Budget);

// A suppressing soldier's trigger, as its TacticsFireAt runs it each frame: the order's start is kept from the frame the
// order turns to suppress; the trigger is down Burst seconds of every Burst + Pause from then (Percent_FloatFloat).
struct FFire {
  bool bWas = false;   // the order was suppress last frame
  double Since = 0;    // when it turned to suppress
  bool bFiring = false;
};
void FireStep(const FSpec &Spec, bool bSuppress, double Now, FFire &State);
// Whether a Character soldier under Order (EOrder), moving at Speed (cm/s), with its trigger down or not, crouches.
bool CrouchStep(const FSpec &Spec, int32 Order, double Speed, bool bFiring);

// Reads a spec from a compile request; false with OutWhy on a bad value.
bool ReadSpec(const TSharedPtr<FJsonObject> &Payload, FSpec &Out, FString &OutWhy);

// The assets a compile writes beside the soldier Blueprint, by its path (/Game/AI/BP_Soldier).
struct FNames {
  FString Folder, Blackboard, Tree, Query, Advance, Threat, Claims;
};
FNames NamesFor(const UBlueprint &Soldier);

// The query asset written for Spec (its options and tests replaced; the advance query for an AdvanceSpec), and the
// spec read back from one (bAdvanceQuery set for an advance query); false when the asset is not one this compile wrote.
void WriteQuery(UEnvQuery &Query, const FSpec &Spec, UClass &ThreatContext, UClass &ClaimsContext);
bool ReadQuery(const UEnvQuery &Query, FSpec &Out, UClass *&OutThreat, UClass *&OutClaims, FString &OutWhy);

// The engine assets of the squad, loaded or made beside the soldier (Created lists the new ones).
struct FAssets {
  UBlackboardData *Blackboard = nullptr;
  UBehaviorTree *Tree = nullptr;
  UEnvQuery *Query = nullptr;
  UEnvQuery *Advance = nullptr;
  UBlueprint *Threat = nullptr; // EnvQueryContext Blueprints
  UBlueprint *Claims = nullptr;
  TArray<FString> Created;
};
// bCreate false: only loads, and fails on a missing one (the audit).
bool Assets(const UBlueprint &Soldier, bool bCreate, FAssets &Out, FString &OutWhy, FString &OutCode);
void WriteBlackboard(UBlackboardData &Blackboard);
void WriteTree(UBehaviorTree &Tree, UBlackboardData &Blackboard, UEnvQuery &Advance, const FSpec &Spec);
// The tree as this compile writes it (a selector on the soldier's TacticsOrder: Cover, while its cover key is set,
// moves there and holds; Advance waits a moment, asks the advance query into the cover key, moves there and holds;
// Suppress, its focus kept on the threat, turns to it and holds; else it holds), its hold, jitter and accept radius into Out; false with
// OutWhy when it is not.
bool ReadTree(const UBehaviorTree &Tree, const UEnvQuery &Advance, FSpec &Out, FString &OutWhy);

// The recipes: the soldier runs the tree and puts its threat on the Blackboard; the threat context answers that
// threat or the player; the claims context answers every other soldier's claimed cover.
TSharedPtr<FJsonObject> SoldierRecipe(const UBehaviorTree &Tree, const UEnvQuery &Query, const UClass &Soldier, const FSpec &Spec);
TSharedPtr<FJsonObject> ThreatRecipe();
TSharedPtr<FJsonObject> ClaimsRecipe();

// Keys and variable names the parts share.
inline const TCHAR *const CoverKey = TEXT("TacticsCover");
inline const TCHAR *const ThreatKey = TEXT("TacticsThreat");
inline const TCHAR *const Tag = TEXT("SquadTactics");

// The audit: the compiled squad judged in the editor world on the scenario Payload gives (squad points, threat).
TSharedPtr<FJsonObject> Audit(UWorld &World, UBlueprint &Soldier, const TSharedPtr<FJsonObject> &Payload, FString &OutWhy, FString &OutCode);
/** The proof's planStates (whole, 0-2000, default 200) and fireFrames (whole, 0-20000, default 600) from Payload; false
    with why for any other, read before anything is written or staged. */
bool ReadProofCounts(const TSharedPtr<FJsonObject> &Payload, int32 &OutPlanStates, int32 &OutFireFrames, FString &OutWhy);
// The Play test facts (keepPlayTest) for every soldier of the class in the open level.
TArray<FString> PlayFacts(UWorld &World, const UClass &Class, const FSpec &Spec);
} // namespace McpTactics

class FMcpBridgeWebSocket;
class UEngineWireSubsystem;
namespace McpTactics {
// manage_ai's handler table form, for compile_squad_tactics and audit_squad_tactics.
bool HandleSquadTactics(UEngineWireSubsystem *Bridge, const FString &RequestId, const TSharedPtr<FJsonObject> &Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpTactics
