// Copyright (c) 2025 EngineWire Contributors
// Boss encounters (manage_combat compile_boss_encounter, audit_boss_encounter): a fight written onto a Pawn Blueprint and
// run at a fixed 10 steps a second. The boss has health and phases; each phase begins when health falls to a share of
// the most (the first at full health) with a transition the boss cannot be hurt in (the first phase's is its intro),
// then loops its attack slots: each slot an attack (a telegraph, an active part that strikes everything in its radius
// once, a recovery) and an idle after it. The loops are scheduled by clingo against the encounter's rules (gap: the
// time from one strike's end to the next one's start, recovery, idle and telegraph, is at least the gap; punish: each
// loop has a punishable attack whose recovery and idle give the punish window; variety: no attack twice in a row;
// cover: every attack a phase has is used; length: a loop lasts within the bounds), with the least idle; an impossible
// encounter names the rules that conflict. The model below is the Blueprint's step, step for step; the audit holds the
// compiled functions to it and model-checks the encounter as a state machine against a player's damage.
#pragma once

#include "CoreMinimal.h"

class AActor;
class FJsonObject;
class UBlueprint;
class UClass;
class UWorld;

namespace McpBoss {
enum class EStage : int32 { Telegraph = 0, Active = 1, Recovery = 2, Idle = 3, Transition = 4 };

constexpr double StepSeconds = 0.1;
inline int32 Steps(double Seconds) { return FMath::RoundToInt(Seconds / StepSeconds); }
// Steps as seconds, divided so a tenth reads as written (3 steps: 0.3, not 3 * 0.1).
inline double SecondsOf(int32 InSteps) { return InSteps / 10.0; }

struct FAttack {
  FString Name;
  int32 Tele = 8, Active = 3, Recovery = 12; // steps
  double Damage = 25, Radius = 400;
  bool bPunish = false;
};

struct FSlot {
  int32 Attack = 0, Idle = 0;
};

struct FPhase {
  FString Name;
  double Below = 1.0;      // share of the most health the phase begins at (the first: 1)
  int32 Transition = 15;   // steps
  TArray<int32> Attacks;   // what the loop may use
  int32 Slots = 0;         // slots in the loop
  TArray<int32> Fixed;     // a loop the request gave (attacks), else empty
  TArray<int32> FixedIdle; // and its idles, else empty
  TArray<FSlot> Loop;      // the scheduled loop
};

struct FRules {
  int32 MinTelegraph = 5, MinGap = 10, MinPunish = 15, MinLoop = 40, MaxLoop = 200, MaxIdle = 30; // steps
};

struct FSpec {
  double MaxHealth = 1000, EngageRadius = 2000;
  TArray<FAttack> Attacks;
  TArray<FPhase> Phases;
  FRules Rules;
  int32 LoopSteps(int32 Phase) const;
};

struct FState {
  double Health = 0;
  int32 Phase = 0, Slot = 0, Stage = 4, Left = 1;
  bool bDead = false, bTurned = false;
  int32 Fired = -1, Warned = -1; // the attack that struck, and whose telegraph began, this step
};

// The state the fight begins in: full health, the first phase's intro.
FState Start(const FSpec &Spec);
// One step.
void Step(const FSpec &Spec, FState &S);
// Damage from anyone but the boss.
void Hurt(const FSpec &Spec, double Damage, FState &S);
bool Same(const FState &Model, const FState &Real, FString &OutWhy);

FSpec Defaults();
bool ReadSpec(const TSharedPtr<FJsonObject> &Payload, FSpec &Out, FString &OutWhy);
// The rules the payload sends over InOut (the ones a class was compiled with, or the defaults); false, with OutWhy, when
// one is out of its range, as every other boss input is refused.
bool ReadRules(const TSharedPtr<FJsonObject> &Payload, FRules &InOut, FString &OutWhy);
// What a compiled class (its defaults) or a placed boss holds; false when it holds no encounter (OutWhy empty) or one
// whose arrays do not fit together (OutWhy says how).
bool ReadObject(const UClass &Class, const void *Object, FSpec &Out, FString &OutWhy);

// The schedule.
enum class EPlan : uint8 { Solved, Impossible, Timeout, Error };
struct FPlan {
  EPlan Outcome = EPlan::Error;
  TArray<FString> Conflict; // the rules that cannot all hold
  bool bMinimal = false, bOptimal = false;
  int32 Idle = 0;
  FString Why;
  double Seconds = 0;
};
TArray<FString> RuleNames();
// The loops into Spec.Phases[].Loop.
FPlan Plan(FSpec &Spec, double BudgetSeconds);
// The rules a phase's loop breaks, checked without the solver (telegraph: an attack's telegraph is too short).
TArray<FString> Broken(const FSpec &Spec, int32 Phase);

// The encounter as a state machine against a player who may hit for Hit damage each step.
struct FExplore {
  bool bComplete = false;
  int32 States = 0;
  TArray<int32> Reach;      // per phase the fewest steps to it, -1 when never
  int32 Stuck = 0;          // reachable states the boss can no longer be beaten from
  int32 Kill = -1;          // the fewest steps to beat it
  int32 Skipped = -1;       // a phase left before its loop was seen once, else -1
  int32 SkipSteps = -1;     // the fewest steps to that
  TArray<int32> SkipTrace;  // the steps each phase began at on that trace
};
FExplore Explore(const FSpec &Spec, double Hit, int32 MaxStates);

TSharedPtr<FJsonObject> Recipe(const FSpec &Spec);

// A spawned boss's compiled functions, called from C++.
FState ReadState(const AActor &Boss);
void WriteState(AActor &Boss, const FState &State);
bool CallStep(AActor &Boss);
bool CallHurt(AActor &Boss, double Damage, AActor *Causer);

TSharedPtr<FJsonObject> Audit(UWorld &World, UBlueprint &Blueprint, const TSharedPtr<FJsonObject> &Payload, FString &OutWhy, FString &OutCode);
} // namespace McpBoss
