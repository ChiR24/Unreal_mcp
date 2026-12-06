// Copyright (c) 2025 EngineWire Contributors
//
// What a duplicated asset needs before it works like its source (duplicate_asset, one asset or a folder of them).

#pragma once

#include "Domains/BlueprintGraph/Expression/McpBPGraphMathExpr.h"
#include "Domains/NiagaraAuthoring/Assets/McpNiagaraNewSystem.h"
#include "Engine/Blueprint.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "NiagaraSystem.h"

// A Blueprint copy's variables get new GUIDs, and its Math Expressions still named the source's (they failed to
// compile until each expression was set again by name). A Niagara system copy could not start until something
// compiled it: every component playing it logged "Error initializing data interfaces" and stopped.
inline void McpPrepareAssetCopy(const FString& SourcePath, UObject* Copy)
{
    UBlueprint* CopyBlueprint = Cast<UBlueprint>(Copy);
    if (UBlueprint* Source = CopyBlueprint ? Cast<UBlueprint>(McpLoadAsset(SourcePath)) : nullptr)
    {
        McpBlueprintMathExpression::RebindDuplicatedExpressions(*Source, *CopyBlueprint);
    }
    if (UNiagaraSystem* System = Cast<UNiagaraSystem>(Copy))
    {
        McpCompileNiagaraSystem(*System);
    }
}
