// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Domains/Inventory/Economy/McpEconomy.h"
#include "Dom/JsonObject.h"
#include "Misc/PackageName.h"

class UMcpGenericDataAsset;

// manage_inventory audit_economy's input (McpEconomyReader.cpp): inventory assets and inline stacks as McpEconomy items
// and exchanges.
namespace McpEconomyAudit
{
struct FReader
{
    McpEconomy::FProblem Problem;
    TArray<FString> Paths; // per item: the asset path, or the name given inline

    int32 Item(const FString& Name)
    {
        const int32 Known = Paths.IndexOfByPredicate([&Name](const FString& Path) { return Path.Equals(Name, ESearchCase::IgnoreCase); });
        if (Known != INDEX_NONE)
        {
            return Known;
        }
        Problem.Items.Add(FPackageName::GetShortName(Name));
        return Paths.Add(Name);
    }
};

// A recipe, loot table or priced item as exchanges (prices in the Currency item's path).
void ReadAsset(FReader& Reader, const UMcpGenericDataAsset& Asset, const FString& Currency);

// The {item, quantity} stacks in Object's Field.
TArray<McpEconomy::FStack> StacksOf(FReader& Reader, const TSharedPtr<FJsonObject>& Object, const TCHAR* Field);
} // namespace McpEconomyAudit
