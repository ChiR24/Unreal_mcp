// Copyright (c) 2025 EngineWire Contributors
// Systemic crime (blueprint.compile_wanted_system, blueprint.audit_wanted_system): a wanted level written into an Actor
// Blueprint from the Wanted recipe, and a model checker that proves it. The checker drives the machine through every
// state it can reach (crimes witnessed and not, the police gaining and losing sight, time passing) and judges each
// transition, so a heat that never cools, a level that flickers at a threshold or a level nothing can reach is found
// with the actions that lead to it.
#pragma once

#include "CoreMinimal.h"

class FJsonObject;
class UClass;

namespace McpWanted {
// What the machine is: the heat, the level, the seconds out of sight and whether the police see the player now.
struct FState {
  double Heat = 0.0;
  int32 Level = 0;
  double Unseen = 0.0;
  bool bSeen = false;
};

struct FCrime {
  FName Name;
  double Heat = 0.0;
};

// The settings the Blueprint carries: the level rises at each threshold and falls Margin below it.
struct FConfig {
  double MaxHeat = 100.0;
  TArray<double> Thresholds;
  double Margin = 5.0;
  double Decay = 2.0;
  double Cooldown = 5.0;
  TArray<FCrime> Crimes;
  TArray<int32> Responses;
};

// Why a configuration is refused, or empty: thresholds rising within (0, MaxHeat], a response per level, no negatives.
FString Refusal(const FConfig &Config);

// A wanted system the checker can drive. Set puts it in a state; the three calls are the Blueprint's own functions.
class IMachine {
public:
  virtual ~IMachine() = default;
  virtual FState Get() const = 0;
  virtual void Set(const FState &State) = 0;
  virtual void Crime(FName Name, bool bWitnessed) = 0;
  virtual void Seen(bool bSeen) = 0;
  virtual void Advance(double Seconds) = 0;
  // The responders the level calls (GetResponseUnits); false when it has none.
  virtual bool Units(int32 Level, int32 &Out) = 0;
};

struct FCheckSpec {
  double StepSeconds = 1.0;
  int32 MaxStates = 5000;
};

struct FRule {
  int32 Checked = 0;
  int32 Failed = 0;
};

struct FViolation {
  FString Rule;
  FString Where;
  TArray<FString> Trace; // the actions from the start that reach the state where it broke
};

struct FCheck {
  TArray<TPair<FString, FRule>> Rules;
  TArray<FViolation> Violations;
  int32 States = 0;
  int32 Transitions = 0;
  bool bComplete = true; // every reachable state explored (false: MaxStates reached first)
  TArray<int32> Reached; // the levels some state holds
  int32 Failed() const;
};

// Explores every state reachable from rest (no heat, level 0, unseen) and judges: bounds, band (the level is the
// thresholds the heat has reached, and never falls until the heat is Margin below), unwitnessed (a crime no one sees
// changes nothing), escalation (a seen crime never lowers heat or level, and a worse crime never gives a lower level), seen_holds (time
// in sight changes nothing), decay (time never raises heat or level), reachable (every level), escape (out of sight,
// time brings any state back to level 0) and response (a response for each level, never fewer for a higher one).
FCheck Check(IMachine &Machine, const FConfig &Config, const FCheckSpec &Spec);

// The check as a reply: verdict (pass, fail, or inconclusive when the search was cut short), rules, violations.
TSharedPtr<FJsonObject> Report(const FCheck &Check, const FConfig &Config);

// A Blueprint class with the Wanted contract (ReportCrime, SetSeen, AdvanceWanted, GetResponseUnits and the Wanted
// variables), checked on a transient instance: its settings are its class defaults. Null with OutError (and OutCode
// NOT_A_WANTED_SYSTEM or INVALID_ARGUMENT) when the class lacks a part or its settings are refused.
TSharedPtr<FJsonObject> AuditClass(UClass *Class, const FCheckSpec &Spec, FString &OutError, FString &OutCode);
} // namespace McpWanted
