// Copyright (c) 2025 EngineWire Contributors
//
// Polylines for road planning: distances along one, a point at a distance, a stretch of one, the nearest point on one,
// the way into a node from an end, and an end cut back to a distance from a node.

#pragma once

#include "CoreMinimal.h"

namespace McpLanes::Polyline
{
// Distance along P at each point.
TArray<double> Along(const TArray<FVector>& P);
FVector Sample(const TArray<FVector>& P, const TArray<double>& D, double S);
// The polyline from S0 to S1 (S1 not after S0 runs through the end of a closed road, back from its start).
TArray<FVector> Slice(const TArray<FVector>& P, const TArray<double>& D, double S0, double S1);
// How far X is from P, and S, the distance along P of the nearest point.
double Nearest(const TArray<FVector>& P, const TArray<double>& D, const FVector& X, double& S);
// The way into a node from a piece's end there.
FVector Inward(const TArray<FVector>& P, bool bAtEnd);
// The piece cut back from its end at a node until it stands TrimCm from the node.
void Trim(TArray<FVector>& P, bool bAtEnd, const FVector& Node, double TrimCm);
} // namespace McpLanes::Polyline
