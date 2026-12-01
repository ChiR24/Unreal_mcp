// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

// A game economy read as exchanges between item stocks (Domains/Inventory/Economy): a crafting recipe, a vendor's buy
// or sell, a loot roll, a trade. Each takes some items and gives others. Exchanges that take nothing are faucets (an
// enemy's drop, a quest reward): their output is meant to flow. Everything else must not make something from nothing.
// - Arbitrage: a mix of exchanges that can run, each run some non-negative number of times, that leaves no stock lower
//   and some stock higher (buy ore, smelt it, sell the bar for more gold than the ore cost). Found exactly as a linear program:
//   maximize the total net gain over the run counts x in [0, 1], subject to every item's net change >= 0. A positive
//   optimum is an arbitrage loop, and the exchanges it runs are the loop (counts relative to the least used one).
// - Obtainable: items reachable from the faucets and the starting stock by exchanges whose inputs are all obtainable.
// - Unobtainable items, dead exchanges (an input never obtainable) and items nothing takes (no sink: they pile up).
// These three and the faucets are judged by rule set economy (engine E5, Resources/Rules/economy.dl).
namespace McpEconomy
{
struct FStack
{
    int32 Item = 0;
    double Quantity = 1.0;
};

struct FExchange
{
    FString Name;
    FString Kind; // recipe, buy, sell, loot, trade
    TArray<FStack> Inputs;
    TArray<FStack> Outputs;
};

struct FProblem
{
    TArray<FString> Items;
    TArray<FExchange> Exchanges;
    TArray<int32> Start;     // items the player starts with (any quantity)
    TArray<int32> Terminal;  // items meant to pile up (score, an ending's token): no sink is not reported for them
};

struct FLoopRun
{
    int32 Exchange = 0;
    double Times = 0.0; // runs per run of the least used exchange in the loop
};

struct FResult
{
    FString Error;
    bool bArbitrage = false;
    TArray<FLoopRun> Loop;
    TArray<FStack> Gain;        // the loop's net gain per item, for the least used exchange run once
    TArray<int32> Faucets;      // exchanges that take nothing
    TArray<bool> Obtainable;    // per item
    TArray<int32> DeadExchanges;
    TArray<int32> NoSink;       // items no exchange takes, not terminal
};

FResult Analyze(const FProblem& Problem);
} // namespace McpEconomy
