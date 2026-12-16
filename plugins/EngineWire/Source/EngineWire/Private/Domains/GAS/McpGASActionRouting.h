#pragma once

#include "Domains/GAS/McpGASRequestContext.h"

namespace McpGASHandlers
{
bool HandleGASComponents(const FGASRequestContext& Context, const FString& SubAction);
bool HandleGASStartingData(const FGASRequestContext& Context, const FString& SubAction);
bool HandleGASAttributes(const FGASRequestContext& Context, const FString& SubAction);
bool HandleGASAbilityBasics(const FGASRequestContext& Context, const FString& SubAction);
bool HandleGASAbilityPolicies(const FGASRequestContext& Context, const FString& SubAction);
bool HandleGASEffectsMagnitude(const FGASRequestContext& Context, const FString& SubAction);
bool HandleGASEffectsExecutionCues(const FGASRequestContext& Context, const FString& SubAction);
bool HandleGASEffectsStackingTags(const FGASRequestContext& Context, const FString& SubAction);
bool HandleGASCueNotify(const FGASRequestContext& Context, const FString& SubAction);
bool HandleGASInfo(const FGASRequestContext& Context, const FString& SubAction);
bool HandleGASLiveState(const FGASRequestContext& Context, const FString& SubAction); // McpGASLiveState.cpp
bool HandleGASAbilitySets(const FGASRequestContext& Context, const FString& SubAction);
bool HandleGASAudit(const FGASRequestContext& Context, const FString& SubAction); // Audit/McpGASKitHandler.cpp
// Authoring/: the mutations that compile, verify and save what they wrote.
bool HandleGASAbilityTags(const FGASRequestContext& Context, const FString& SubAction);
bool HandleGASAttributeValues(const FGASRequestContext& Context, const FString& SubAction);
bool HandleGASEffectModifiers(const FGASRequestContext& Context, const FString& SubAction);
bool HandleGASModifierMagnitude(const FGASRequestContext& Context, const FString& SubAction);
bool HandleGASTagRegistry(const FGASRequestContext& Context, const FString& SubAction);
}
