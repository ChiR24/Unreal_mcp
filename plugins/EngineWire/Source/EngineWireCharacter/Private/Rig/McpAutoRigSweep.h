// Copyright (c) 2025 EngineWire Contributors
#pragma once

// sweep_deformation's pieces: the rest surface's measures every pose is held against (McpAutoRigSweepRest), and one
// bone swept through its poses (McpAutoRigSweep).

#include "Rig/McpAutoRig.h"

namespace McpAutoRig
{
/** A bone's limits: the absolute ones, or the reference skin's own in the same poses when it does worse. */
struct FSweepLimit
{
	double Volume, Folds, Torn;
	int32 Crossings;
	bool bReference = false;
};

/** What a bone's poses did to its region, worst over the poses. */
struct FSweepRow
{
	double Volume = 0.0;
	double Folds = 0.0;
	double Torn = 0.0;
	double Stretch = 1.0;
	int32 Crossings = 0;
	int32 Contact = 0;
	FString Class;
	int32 Poses = 0;
	FString WorstPose;
	int32 Region = 0;
	bool bVolumeChecked = false;
};

/** The rest surface: each triangle's nearest bone segment, its crossings, the weld distance, each triangle's normal and
 *  dominant bone. */
struct FSweepRest
{
	TArray<int32> NearestOwner;
	TSet<uint64> RestPairs;
	TSet<int32> RestOverlap;           // triangles in a rest pair
	double Weld = 0.0;
	TArray<FVector3d> RestNormal;
	TArray<int32> Dominant;
};
FSweepRest ReadSweepRest(const FSurface& Surface, const FSkeleton& Skeleton, const TArray<TArray<FInfluence>>& Weights, bool bSelfIntersections, const std::atomic<bool>* Stop);

/** What a pose of a bone (Carried: itself and its subtree) does to each triangle: 1 carried as one piece, 2 left where it was,
 *  0 when its corners follow both. */
TArray<uint8> SidesOf(const FSurface& Surface, const FSkeleton& Skeleton, const TArray<TArray<FInfluence>>& Weights, const TArray<bool>& Carried);

/** Bone B posed to the ends of its anatomical range (Anatomy given) or bent and twisted uniformly; Carried marks the
 *  bones it carries. */
void SweepBone(const FSurface& Surface, const FSkeleton& Skeleton, const TArray<TArray<FInfluence>>& Weights, const FSweepOptions& Options, const FSweepRest& Rest,
	const FAnatomy* Anatomy, const TArray<bool>& Carried, const FSweepLimit& Limit, int32 B, FSweepRow& Row);
} // namespace McpAutoRig
