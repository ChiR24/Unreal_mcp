// Copyright (c) 2025 EngineWire Contributors
//
// The standing spots place_smart_objects finds round an actor when given a count of slots.

#pragma once

#include "CoreMinimal.h"

class AActor;
class UWorld;

namespace McpCrowd
{
struct FRingSpot
{
	FVector At;
	double Yaw;
};

// Why candidate spots were turned down, for the refusal.
struct FRingTurnedDown
{
	int32 OffNavmesh = 0, Blocked = 0, Cut = 0;
};

/** Clear standing spots round Owner an agent can walk to from From (null: the largest group of them the navmesh
 *  joins), Count of them as far apart as they go, each facing Owner. */
TArray<FRingSpot> RingSpots(UWorld* World, AActor* Owner, int32 Count, double Radius, double HalfHeight, const FVector* From, FRingTurnedDown& Down);
} // namespace McpCrowd
