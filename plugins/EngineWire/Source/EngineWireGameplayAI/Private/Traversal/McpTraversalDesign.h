// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Traversal/McpTraversal.h"

namespace McpTraversal
{
struct FCourseSpec
{
	FVector Start = FVector::ZeroVector;
	bool bTo = false;
	FVector To = FVector::ZeroVector;
	int32 Hops = 8;
	double Difficulty = 0.75;
	double SizeCm = 150.0;
	double StartHeightCm = 0.0;
	double Yaw = 0.0;
	int32 Seed = 1;
};

struct FPillar
{
	FVector Top = FVector::ZeroVector;  // the middle of its top face
	double Yaw = 0.0;
	double BottomZ = 0.0;
};

/** The ground's height under At (straight down, pawns ignored); the lowest double when there is none. */
double GroundBelow(UWorld* World, const FVector& At, const FCollisionQueryParams& Params);

/** The pillars of a course to Spec (the first at Start); false with Error when a hop finds no room. */
bool Design(UWorld* World, const FMoves& Moves, const FCourseSpec& Spec, TArray<FPillar>& Out, FString& Error);
} // namespace McpTraversal
