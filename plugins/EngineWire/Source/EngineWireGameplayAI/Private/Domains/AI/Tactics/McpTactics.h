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
};

// One grid point as the tests see it.
struct FRaw {
  FVector At = FVector::ZeroVector;
  bool bCovered = false;     // the line from the threat's eye to the crouch eye is blocked
  bool bPeek = false;        // the line to the standing eye is clear
  float Move = 0;            // straight-line distance from the soldier
  float Threat = 0;          // from the threat
  float Dot = 0;             // threat's facing against the line to the point, in 2D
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

// Reads a spec from a compile request; false with OutWhy on a bad value.
bool ReadSpec(const TSharedPtr<FJsonObject> &Payload, FSpec &Out, FString &OutWhy);

// The assets a compile writes beside the soldier Blueprint, by its path (/Game/AI/BP_Soldier).
struct FNames {
  FString Folder, Blackboard, Tree, Query, Threat, Claims;
};
FNames NamesFor(const UBlueprint &Soldier);

// The query asset written for Spec (its options and tests replaced), and the spec read back from one; false when the
// asset is not one this compile wrote.
void WriteQuery(UEnvQuery &Query, const FSpec &Spec, UClass &ThreatContext, UClass &ClaimsContext);
bool ReadQuery(const UEnvQuery &Query, FSpec &Out, UClass *&OutThreat, UClass *&OutClaims, FString &OutWhy);

// The engine assets of the squad, loaded or made beside the soldier (Created lists the new ones).
struct FAssets {
  UBlackboardData *Blackboard = nullptr;
  UBehaviorTree *Tree = nullptr;
  UEnvQuery *Query = nullptr;
  UBlueprint *Threat = nullptr; // EnvQueryContext Blueprints
  UBlueprint *Claims = nullptr;
  TArray<FString> Created;
};
// bCreate false: only loads, and fails on a missing one (the audit).
bool Assets(const UBlueprint &Soldier, bool bCreate, FAssets &Out, FString &OutWhy, FString &OutCode);
void WriteBlackboard(UBlackboardData &Blackboard);
void WriteTree(UBehaviorTree &Tree, UBlackboardData &Blackboard, UEnvQuery &Query, const FSpec &Spec);
// The tree as this compile writes it (wait, ask the query into the cover key, move there, hold), its hold and accept
// radius into Out; false with OutWhy when it is not.
bool ReadTree(const UBehaviorTree &Tree, const UEnvQuery &Query, FSpec &Out, FString &OutWhy);

// The recipes: the soldier runs the tree and puts its threat on the Blackboard; the threat context answers that
// threat or the player; the claims context answers every other soldier's claimed cover.
TSharedPtr<FJsonObject> SoldierRecipe(const UBehaviorTree &Tree);
TSharedPtr<FJsonObject> ThreatRecipe();
TSharedPtr<FJsonObject> ClaimsRecipe(const UClass &Soldier);

// Keys and variable names the parts share.
inline const TCHAR *const CoverKey = TEXT("TacticsCover");
inline const TCHAR *const ThreatKey = TEXT("TacticsThreat");
inline const TCHAR *const Tag = TEXT("SquadTactics");

// The audit: the compiled squad judged in the editor world on the scenario Payload gives (squad points, threat).
TSharedPtr<FJsonObject> Audit(UWorld &World, UBlueprint &Soldier, const TSharedPtr<FJsonObject> &Payload, FString &OutWhy, FString &OutCode);
// The Play test facts (keepPlayTest) for every soldier of the class in the open level.
TArray<FString> PlayFacts(UWorld &World, const UClass &Class, const FSpec &Spec);
} // namespace McpTactics

class FMcpBridgeWebSocket;
class UEngineWireSubsystem;
namespace McpTactics {
// manage_ai's handler table form, for compile_squad_tactics and audit_squad_tactics.
bool HandleSquadTactics(UEngineWireSubsystem *Bridge, const FString &RequestId, const TSharedPtr<FJsonObject> &Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpTactics
