// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Foundation/Solvers/ModelCheck/McpModelCheck.h"

// Quest reachability (Domains/AI/Quests): quests over facts (flags the game keeps: met_the_smith, has_red_key, a
// faction's favour). A quest can be taken and finished when every fact it requires holds and none it forbids does;
// finishing it grants facts and revokes others, and marks it done (a repeatable quest is never marked). The model
// checker (McpModelCheck) searches every order of play: each required quest must be finishable in some play (reachable) and in every
// play (no soft-lock: no reachable state from which it can no longer be finished, such as siding with one faction
// when the main quest needs the other's favour). Facts are capped at McpModelCheck::MaxBits, quests' done marks included.
namespace McpQuestGraph
{
struct FQuest
{
    FString Name;
    TArray<int32> Requires;
    TArray<int32> Forbids;
    TArray<int32> Grants;
    TArray<int32> Revokes;
    bool bRequired = true;
    bool bRepeatable = false;
};

struct FProblem
{
    TArray<FString> Facts;
    TArray<FQuest> Quests;
    TArray<int32> Start; // facts that hold when the game begins
    int32 MaxStates = 1 << 20;
};

struct FQuestResult
{
    bool bReachable = false;
    TArray<int32> Witness;  // quests finished, in order, in the shortest play that finishes this one
    bool bSoftLock = false;
    TArray<int32> SoftLock; // the shortest play after which this quest can no longer be finished
};

struct FResult
{
    FString Error;
    bool bExhausted = false;
    int32 States = 0;
    TArray<FQuestResult> Quests; // per FProblem::Quests
};

FResult Check(const FProblem& Problem);
} // namespace McpQuestGraph
