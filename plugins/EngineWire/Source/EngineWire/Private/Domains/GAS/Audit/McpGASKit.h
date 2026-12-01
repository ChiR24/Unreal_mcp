// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

// manage_gas audit_gas (T051): a kit of gameplay abilities checked for abilities that can never activate, costs and
// cooldowns that do not do what they mean, and balance: the best sustained rotation's damage per second, found as a
// linear program (McpSimplex) over activations per second under cooldowns, cast time and resource regeneration, and the
// time it takes to kill a target. No engine types (McpGASKitHandler.cpp reads the assets). The checks and the outliers
// are rule set gas (engine E5, Resources/Rules/gas.dl); the rotation is the linear program between its two passes.
// Tags match by hierarchy, as an ability system component does: owning A.B counts as owning A.
namespace McpGASKit
{
struct FCost
{
    FString Attribute;
    double Amount = 0.0; // taken per activation (positive: consumed)
    bool bKnown = true;  // a static magnitude
};

struct FAbility
{
    FString Name;
    TArray<FString> Required; // ActivationRequiredTags
    TArray<FString> Blocked;  // ActivationBlockedTags
    TArray<FString> Owned;    // ActivationOwnedTags: granted while it runs
    FString CooldownPolicy;   // empty: no cooldown effect; instant, duration or infinite
    double Cooldown = 0.0;    // seconds, when the duration is static
    bool bCooldownKnown = true;
    bool bCooldownTags = false;
    TArray<FCost> Costs;
    double Damage = 0.0;      // dealt per activation by the effects it applies to a target
    bool bDamageKnown = true;
    double CastTime = 0.0;    // seconds it occupies; 0: the global cooldown
};

struct FProblem
{
    TArray<FAbility> Abilities;
    TArray<FString> Granted;    // tags some effect grants, or the owner starts with
    TArray<FString> Attributes; // attributes the attribute sets define
    TMap<FString, double> Regen; // per resource attribute: regeneration per second
    TMap<FString, double> Pool;  // per resource attribute: what the owner starts with
    double FightSeconds = 60.0;
    double GlobalCooldown = 1.0;
    double TargetHealth = 0.0;  // 0: no time to kill
    double OutlierFactor = 3.0; // an ability alone this many times the median damage per second is an outlier
};

struct FIssue
{
    FString Kind;
    int32 Ability = INDEX_NONE;
    FString Detail;
};

struct FResult
{
    FString Error;               // the rule set did not load (a broken install)
    TArray<FIssue> Issues;
    bool bRotation = false;      // some ability deals damage and the program solved
    double Dps = 0.0;            // the best sustained rotation's damage per second
    TArray<double> Rate;         // per ability: activations per second in that rotation
    TArray<FString> Limits;      // what binds it: cooldowns, cast time, resources
    double TimeToKill = 0.0;     // seconds; 0 when no target health or no damage
};

FResult Audit(const FProblem& Problem);

// Whether an issue of this kind is a defect (true) or a note.
bool IsDefect(const FString& Kind);

// Tag Owned matches Wanted when it is Wanted or under it (A.B matches A).
bool Matches(const FString& Owned, const FString& Wanted);
} // namespace McpGASKit
