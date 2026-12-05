// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "EngineUtils.h"
#include "Foundation/McpCapabilityPrincipal.h"

// What audit_budgets' content checks (McpPerfBudgetContent.cpp, McpPerfBudgetTextures.cpp) share: the level walked as
// the request may read it, and an offender list held to its worst entries.
namespace McpPerfBudgets
{
/** The actors of World the request may read, with each of their registered components of type T. */
template <typename T, typename F>
void ForEachComponent(UWorld* World, F&& Visit)
{
    for (TActorIterator<AActor> It(World); It; ++It)
    {
        if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(*It))
        {
            continue;
        }
        TInlineComponentArray<T*> Components(*It);
        for (T* Component : Components)
        {
            if (Component && Component->IsRegistered())
            {
                Visit(*It, Component);
            }
        }
    }
}

/** Rows set on Row as Field, sorted worst first by the caller; past twenty, moreNotShown counts the rest. */
void SetRows(const TSharedPtr<FJsonObject>& Row, const TCHAR* Field, TArray<TSharedPtr<FJsonValue>> Rows);
} // namespace McpPerfBudgets
