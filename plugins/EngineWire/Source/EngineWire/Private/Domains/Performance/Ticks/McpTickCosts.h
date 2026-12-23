// Copyright (c) 2025 EngineWire Contributors

#pragma once

#include "CoreMinimal.h"
#include "UObject/Script.h"

class FJsonObject;
class UWorld;
struct FFrame;

// What the Event Ticks of a running game's Blueprints cost, class by class, for run_benchmark. While a probe lives, the
// Event Tick of every loaded Blueprint class runs through a timing call that hands on to the function it had. Game thread.
class FMcpTickCosts
{
public:
    FMcpTickCosts();
    ~FMcpTickCosts();
    FMcpTickCosts(const FMcpTickCosts&) = delete;
    FMcpTickCosts& operator=(const FMcpTickCosts&) = delete;

    // worldTickMs, blueprintTickMs and tickCosts (the costliest classes first), per frame over the Frames timed: how much of
    // it went to actors outside the player's picture is what switching off their tick saves. World is the running game.
    void DescribeInto(const TSharedRef<FJsonObject>& Result, const UWorld* World, int32 Frames) const;

private:
    struct FSpent
    {
        FName Class;
        uint64 Cycles = 0;
    };
    static void Timed(UObject* Context, FFrame& Stack, RESULT_DECL);

    TMap<const UFunction*, FNativeFuncPtr> Runs; // each Event Tick timed, and the function it had
    TArray<TWeakObjectPtr<UFunction>> Events;    // the same, to be put back
    TMap<TWeakObjectPtr<UObject>, FSpent> Spent; // by the actor or component that ticked
};
