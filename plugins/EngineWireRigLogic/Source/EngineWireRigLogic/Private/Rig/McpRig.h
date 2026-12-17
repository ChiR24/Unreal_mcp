// Copyright (c) 2025 EngineWire Contributors
#pragma once

// MetaHuman rig profiles and checks, the part that needs no engine: the DNA's joint behaviour as
// plain data, the bound on what removing a joint's animation can move, and the per-LOD pruning that keeps every
// point within a tolerance.
// - The joint behaviour is a sparse matrix per joint group: rows are joint attributes (9 per joint: translation in
//   cm, Euler rotation in degrees, scale), columns are inputs (raw controls, then corrective PSD, machine-learned and
//   RBF controls), and the first Lods[l] rows are evaluated at LOD l.
// - Input ranges are the ones RigLogic and its anim node can produce, read from the DNA: a raw control fed from an
//   animation curve or the GUI-to-raw table is clamped to [0, 1] (the anim node clamps curves, the table clamps its
//   outputs); a raw control the anim node fills from a driver joint's quaternion (named <joint>.x/.y/.z/.w or
//   .qx/.qy/.qz/.qw) spans [-1, 1]; a PSD is min(1, weight x the product of its inputs clamped to [0, 1]), its interval
//   computed exactly from the DNA's PSD table; machine-learned and RBF outputs have no bound RigLogic enforces, so a
//   row reading one is never pruned.
// - L_inf bound: over the box of input ranges a row r reaches at most max(sum of each entry's largest product,
//   -sum of each entry's smallest), exactly (attained at a corner of the box).
// - A joint's error: what dropping all of its rows can move any point it carries (its own skinned vertices and its
//   descendants), exact for the bounds: p' - p = T + R(I + D)q - q, so |p' - p| <= |T| + |D q| + |R q - q|,
//   with |T| the translation rows in quadrature, |D q| <= reach x max_i |D_i| (the scale rows; a DNA's neutral
//   scale is 1) and |R q - q| the chord 2 reach sin(theta / 2) of the largest angle theta the rotation rows reach (a
//   composition of rotations turns by at most the sum of their angles, capped at pi).
// - Pruning per LOD: joints taken cheapest first while, on every root-to-leaf chain, the errors of the pruned joints
//   sum to at most that LOD's tolerance (errors along a chain add by the triangle inequality). Each LOD prunes at least
//   what the finer one did, so the LOD rows stay nested prefixes.
// - Ancestor closure: a LOD's joint list holds every joint still animated or skinning there, and every ancestor of
//   one, so the hierarchy composes.

#include "CoreMinimal.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

namespace McpRig
{
constexpr int32 AttrsPerJoint = 9;

struct FGroup
{
	/** Rows evaluated per LOD (non-increasing). */
	TArray<uint16> Lods;
	/** Input (column) and output (joint attribute) indices; Values row-major, Outputs.Num() x Inputs.Num(). */
	TArray<uint16> Inputs;
	TArray<uint16> Outputs;
	TArray<float> Values;
	TArray<uint16> Joints;
};

struct FBehavior
{
	int32 LodCount = 0;
	int32 InputCount = 0;
	TArray<FString> JointNames;
	/** Parent per joint, INDEX_NONE for a root. */
	TArray<int32> Parents;
	/** The DNA's joint list per LOD. */
	TArray<TArray<uint16>> LodJoints;
	TArray<FGroup> Groups;
	/** Per input column: the range it can take (an unbounded column spans +-UE_DOUBLE_BIG_NUMBER); empty means [0, 1]. */
	TArray<FVector2d> InputRanges;
	/** Input columns by kind: raw controls (curve-fed, driver-joint fed), PSD, machine-learned, RBF. */
	int32 CurveControls = 0, DriverControls = 0, PsdControls = 0, MlControls = 0, RbfControls = 0;
};

/** max over x in [0,1]^n of |Row . x|. */
double RowBound(const float* Row, int32 Count);
/** max over x in the box of Ranges (indexed by Inputs) of |Row . x|; infinite when a nonzero entry reads an unbounded
 *  column. */
double RowBound(const float* Row, const uint16* Inputs, int32 Count, const TArray<FVector2d>& Ranges);
/** The displacement of a point at distance Reach turned by at most Angle radians: 2 Reach sin(min(Angle, pi) / 2). */
double Chord(double Reach, double Angle);
/** PSD ranges: min(1, Weight x product of Inputs clamped to [0, 1]) over the input ranges. */
FVector2d PsdRange(double Weight, const TArray<FVector2d>& Inputs);

/** Per LOD and joint: the error of dropping that joint's rows evaluated at the LOD (0 for a joint with none). Reach
 *  per joint in cm. */
TArray<TArray<double>> JointErrors(const FBehavior& Rig, const TArray<double>& Reach);

/** The farthest point a joint carries: Points[i] skinned to joint Owners[i] (its own vertices), joint positions for
 *  the descendants. */
TArray<double> Reach(const FBehavior& Rig, const TArray<FVector3d>& JointPositions, const TArray<FVector3d>& Points, const TArray<int32>& Owners);

struct FProfile
{
	/** Per joint: the last LOD at which its animation is kept (INDEX_NONE: pruned at every LOD). */
	TArray<int32> KeptTo;
	/** Per LOD: the joint list after closure, sorted. */
	TArray<TArray<uint16>> LodJoints;
	/** Per LOD: the largest pruned-error sum on any chain (the bound on what any point moves). */
	TArray<double> Bound;
	/** Per LOD: animated joints before and after. */
	TArray<int32> AnimatedBefore, AnimatedAfter;
	/** Joints closure added that the DNA's own LOD list lacked. */
	int32 AncestorsAdded = 0;
};

/** Prunes each LOD within Tolerances[l] (made non-decreasing). Skinning[l]: joints that skin a LOD-l mesh (empty when
 *  the DNA has no geometry, and then no listed joint is dropped from a LOD). */
FProfile Prune(const FBehavior& Rig, const TArray<TArray<double>>& Errors, const TArray<double>& Tolerances, const TArray<TSet<uint16>>& Skinning);

/** The behaviour with each group's rows reordered deepest-kept first, rows pruned at every LOD dropped, inputs left
 *  with no entry dropped, LOD row counts recounted and the LOD joint lists replaced. */
FBehavior Apply(const FBehavior& Rig, const FProfile& Profile);

/** A sweep's plateau: the share of its last steps (each the response's movement over one step) that move under 1% of
 *  the sweep's mean step; 0 for a sweep that does not move. */
double PlateauFraction(const TArray<double>& Steps);

/** Every listed joint's parent is listed at the same LOD, and each LOD's rows are a prefix of the finer LOD's. */
int32 ClosureViolations(const FBehavior& Rig);
} // namespace McpRig
