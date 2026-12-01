// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Domains/GAS/Audit/McpGASKit.h"
#include "Dom/JsonObject.h"

class UGameplayAbility;
class UGameplayEffect;

// manage_gas audit_gas's input (McpGASKitReader.cpp): abilities, effects and attribute sets read into McpGASKit.
namespace McpGASKitReader
{
struct FOptions
{
    FString Health = TEXT("Health"); // damage lowers it (negative additive modifiers)
    FString Damage = TEXT("Damage"); // a meta attribute damage raises (positive additive modifiers)
};

// Every attribute of every loaded attribute set class, with its default base value.
void ReadAttributes(McpGASKit::FProblem& Problem);

// The tags Effect grants to whoever has it.
TArray<FString> GrantedTags(const UGameplayEffect& Effect);

// One ability's tags, cost, cooldown and the damage of the effects its graphs apply to a target.
McpGASKit::FAbility ReadAbility(const UGameplayAbility& Ability, const FOptions& Options);
} // namespace McpGASKitReader
