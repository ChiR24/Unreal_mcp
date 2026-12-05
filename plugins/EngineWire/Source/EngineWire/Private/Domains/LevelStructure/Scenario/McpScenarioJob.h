// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Domains/LevelStructure/Scenario/McpScenario.h"

class FMcpBridgeWebSocket;
class UEngineWireSubsystem;
class UWorld;

// One generate_scenario request between the game thread and the solver: the handler measures the objects and traces
// the ground on the game thread, the variants are solved on a worker within the request's budget, and Finish spawns and
// replies back on the game thread.
namespace McpScenario
{
struct FJob
{
    FProblem Problem;
    TArray<FDraw> Draws;  // the variants prepared before the budget ran out, in order
    int32 Variants = 1;   // asked for: the ones past Draws are reported timeout
    int32 Seed = 0;
    bool bSpawn = true;
    double Deadline = 0.0; // FPlatformTime seconds
    FString SaveAs;
    TWeakObjectPtr<UWorld> World;
};

/** Each object's choices loaded and measured into Spec (a mesh by its bounds, a class by its radius); empty when all
 *  resolve, else why. */
FString Measure(FSpec& Spec, TArray<TArray<UObject*>>& Assets);

/** Why Spec's name cannot be spawned into World (actors already carry its tag), else empty. */
FString Taken(UWorld* World, const FSpec& Spec);

/** The solved variants spawned (unless a dry run) as one undo step and the reply sent; on the game thread. */
void Finish(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FMcpBridgeWebSocket>& Socket, const FJob& Job,
            const TArray<FSolved>& Solved);
} // namespace McpScenario
