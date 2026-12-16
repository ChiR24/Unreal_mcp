// Copyright (c) 2025 EngineWire Contributors
// What a Gameplay Effect's settings do in play that its asset does not show, said in the reply of the call that set them.
#pragma once

#include "GameplayEffect.h"

namespace McpGASHandlers
{
// A stacking periodic effect on the engine's defaults executes once at every application: an application starts the
// period again (StackPeriodResetPolicy), and a period that starts executes at once (bExecutePeriodicEffectOnApplication).
// Empty for any other effect.
inline FString ApplicationExecutionNote(const UGameplayEffect& Effect)
{
    PRAGMA_DISABLE_DEPRECATION_WARNINGS
    const bool bStacks = Effect.StackingType != EGameplayEffectStackingType::None;
    PRAGMA_ENABLE_DEPRECATION_WARNINGS
    const bool bPeriodic = Effect.DurationPolicy != EGameplayEffectDurationType::Instant && Effect.Period.GetValueAtLevel(1.f) > 0.f;
    if (!bStacks || !bPeriodic || !Effect.bExecutePeriodicEffectOnApplication ||
        Effect.StackPeriodResetPolicy != EGameplayEffectStackingPeriodPolicy::ResetOnSuccessfulApplication)
    {
        return FString();
    }
    return TEXT("Every application of this effect also executes it at that moment (an application starts its period again, and a period "
        "that starts executes at once), so N quick applications deal N executions on top of the periodic ones. For a change per second "
        "that follows the stack count alone, send stackPeriodResetPolicy NeverReset (stacking) or executeOnApplication false (duration).");
}
} // namespace McpGASHandlers
