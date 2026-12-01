// Copyright (c) 2025 EngineWire Contributors
//
// Decompiling placed instances into a short parametric program by equality saturation (Szalinski: Nandi et al.,
// "Synthesizing Structured CAD Models with Equality Saturation and Inverse Transformations", PLDI 2020).
//
// The input is a flat set of instances, each (Translate p (Rotate r (Scale s (Mesh name)))). Rewrites read a Union as a
// set: they add it in other orders (along the principal axis, row-major, by angle round the centroid), split it by
// structure (by mesh, equal-step runs, rings round the centroid), lift shared parts out of it (MapT, MapTR, MapTRS over
// lists), and solvers put a closed form beside a list that fits one within the tolerances (Rep, Tab, Tab2, Polar). The
// smallest program by AST size is extracted, evaluated back to instances and compared with the input.
//
// Terms (vectors are (Vec3 x y z); a rotation is (pitch yaw roll) in degrees, applied as FRotator; n, m are counts):
//   (Mesh name)                     a mesh leaf: name is a symbol
//   (Translate v c) (Rotate v c) (Scale v c)
//   (Union c ...)                   every instance of every child; order is not meaningful
//   (MapT P c)                      instance i: (Translate P_i c)
//   (MapTR P R c)                   instance i: (Translate P_i (Rotate R_i c))
//   (MapTRS P R S mesh)             instance i: (Translate P_i (Rotate R_i (Scale S_i mesh)))
//   (List v ...)                    a list of positions or scales; (RList v ...) a list of rotations
//   (Rep n v)                       n copies of v
//   (Tab n a b)                     v_i = a + i b, i < n (rotations: per component, in degrees)
//   (Tab2 n m a b c)                v_(i m + j) = a + i b + j c, i < n, j < m (row-major)
//   (Polar n centre radius t0 dt)   v_i = centre + radius (cos(t0 + i dt), sin(t0 + i dt), 0), angles in degrees

#pragma once

#include "CoreMinimal.h"
#include "McpEGraph.h"

struct ENGINEWIRE_API FMcpCadInstance
{
	FName Mesh;
	FVector Position = FVector::ZeroVector;
	/** Pitch, yaw, roll in degrees (FRotator order). */
	FVector Rotation = FVector::ZeroVector;
	FVector Scale = FVector::OneVector;
};

struct ENGINEWIRE_API FMcpCadOptions
{
	/** A closed form replaces a list only when every element it gives is this close (world units, degrees, scale). */
	double PositionTolerance = 0.5;
	double AngleTolerance = 0.1;
	double ScaleTolerance = 1e-3;
	/** Shortest equal-step run, ring or list a solver is tried on. */
	int32 MinRun = 3;
	FMcpRunnerLimits Limits;
};

struct ENGINEWIRE_API FMcpCadResult
{
	bool bOk = false;
	FString Error;
	FMcpTerm Input;
	FMcpTerm Program;
	/** AST sizes of the input set and of the program. */
	int32 SizeBefore = 0;
	int32 SizeAfter = 0;
	/** The program's instances against the input's, both ways (Hausdorff distance of the positions), and the rotation
	 *  and scale difference between each instance and its nearest one in the other set. */
	int32 InstancesOut = 0;
	double MaxPositionError = 0.0;
	double MaxRotationError = 0.0;
	double MaxScaleError = 0.0;
	FMcpRunReport Report;
};

/** (Union ...) of the instances, each (Translate p (Rotate r (Scale s (Mesh name)))). */
ENGINEWIRE_API FMcpTerm McpCadTerm(TConstArrayView<FMcpCadInstance> Instances);

/** The decompiling rewrites (permute, partition, lift, solve). */
ENGINEWIRE_API TArray<FMcpRewrite> McpCadRules(const FMcpCadOptions& Options = FMcpCadOptions());

/** The instances a program places. False (and why) for a term outside the grammar above. */
ENGINEWIRE_API bool McpCadEvaluate(const FMcpTerm& Program, TArray<FMcpCadInstance>& OutInstances, FString& OutError);

/** Saturate, extract the smallest program by AST size, evaluate it and measure how far it is from the input. */
ENGINEWIRE_API FMcpCadResult McpCadDecompile(TConstArrayView<FMcpCadInstance> Instances, const FMcpCadOptions& Options = FMcpCadOptions());
