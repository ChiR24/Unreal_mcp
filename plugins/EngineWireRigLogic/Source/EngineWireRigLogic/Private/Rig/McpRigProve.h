// Copyright (c) 2025 EngineWire Contributors
#pragma once

// The truth check on a profile: the original and the pruned rig evaluated through RigLogic on the same controls, and
// how far any joint or skinned vertex moved apart, per LOD, with what each Calculate cost.

#include "Rig/McpRigSource.h"

#if MCP_HAS_RIGLOGIC
class FJsonObject;

namespace McpRig
{
struct FLodProof
{
	double MaxJoint = 0.0;
	double MaxVertex = 0.0;
	FString WorstJoint;
	FString WorstVertex;
	/** Joints the anim node moves at the LOD, before and after. */
	int32 MovedBefore = 0, MovedAfter = 0;
	int32 Samples = 0;
	double P95Before = 0.0;
	double P95After = 0.0;
};

/** Per LOD: every control alone at the top of its range, all there, none, and Random sparse random settings (seeded); joints for all,
 *  skinned vertices of the LOD's meshes for the random ones. Joints measured are those listed in After at the LOD
 *  (where they are: a rotation shows in the joints and vertices it carries, both measured exactly). */
TArray<FLodProof> ProveDeviation(FEval& Before, FEval& After, const FGeometry& Geometry, const FBehavior& Pruned, int32 Random, int32 Seed);

/** The 95th percentile of Cycles, in microseconds. */
double P95Micros(TArray<uint64> Cycles);

/** Runs a frame is timed over: its cost is the fastest of them. Whatever else the machine does (other threads, other
 *  processes, the first run's cold caches) only ever adds time to a run, so the fastest is the frame's own cost
 *  (Chen and Revels, "Robust benchmarking in noisy environments", 2016). */
constexpr int32 FrameRuns = 5;

/** The fastest of FrameRuns calls of Run, which returns the cycles it timed. */
template <typename FnType>
uint64 FastestRun(FnType&& Run)
{
	uint64 Best = MAX_uint64;
	for (int32 R = 0; R < FrameRuns; ++R) Best = FMath::Min(Best, uint64(Run(R)));
	return Best;
}

/** Sparse random raw controls: each on with probability Density, at a uniform value within its range (Ranges[i],
 *  [0, 1] when absent). */
void RandomControls(FRandomStream& Rng, const TArray<FVector2d>& Ranges, int32 Count, double Density, TArray<float>& Out);

TSharedPtr<FJsonObject> RuleRow(int32 Checked, int32 Failed, const FString& Text);
} // namespace McpRig
#endif
