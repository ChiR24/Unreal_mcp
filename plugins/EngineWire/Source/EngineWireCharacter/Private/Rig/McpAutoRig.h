// Copyright (c) 2025 EngineWire Contributors
//
// Auto-rigging, on a skeletal mesh's own surface and skeleton:
// - The solid the surface encloses, voxelized by fast winding number (robust to the holes and overlaps a game mesh has),
//   with neighbouring cells joined only where the straight path between them stays inside (two fingers a cell apart do
//   not join).
// - Medial-axis skeleton fitting: each joint moves, within its cross-section across the bone, to the centre of the
//   largest ball inside the solid there (the ridge of the exact Euclidean distance transform, Felzenszwalb-Huttenlocher),
//   mirrored joints kept mirror images.
// - Bounded biharmonic weights (Jacobson, Baran, Popovic and Sorkine 2011): per bone, the weight minimizing the squared
//   Laplacian energy over the solid, 1 on the bone and 0 on every other bone, bounded to [0, 1], solved by ADMM on one
//   sparse LDLT factorization shared by all bones; then partition of unity by normalization (the paper's own practice),
//   capped to the strongest influences, and mirrored exactly where the mesh is symmetric.
// - A headless range-of-motion sweep: every weighted bone bent and twisted through its range by linear blend skinning,
//   each pose measured for the volume it loses near the bone, triangles it folds over and faces it pushes through each
//   other (BVH triangle tests).
#pragma once

#include "CoreMinimal.h"
#include "McpRigSolvers.h"
#include "McpSpatialCore.h"

class FJsonObject;

namespace McpAutoRig
{
// The skeleton in reference pose and its chains are the rig solvers' own types (McpRigSolvers.h), so the skeleton and
// the chains found here go to the modular rig assembly as they are.
using McpRig::FBone;
using McpRig::FChain;
using McpRig::FSkeleton;

/** The mesh as skinning sees it: unique positions and the triangles over them (any winding). */
struct FSurface
{
	TArray<FVector3d> Positions;
	TArray<int32> Triangles;
};

/** Cells of a regular grid over the solid; only the cells inside carry unknowns. */
struct FSolidGrid
{
	FVector3d Origin = FVector3d::ZeroVector; // centre of cell (0, 0, 0)
	double H = 1.0;
	FIntVector Dims = FIntVector::ZeroValue;
	TArray<int32> CellToUnknown;              // per grid cell: its unknown, or INDEX_NONE outside
	TArray<FIntVector> Cells;                 // per unknown: its cell
	TArray<TArray<int32>> Neighbours;         // per unknown: the unknowns it is joined to (6-neighbourhood, inside path)
	int32 Linear(const FIntVector& C) const { return (C.Z * Dims.Y + C.Y) * Dims.X + C.X; }
	bool InGrid(const FIntVector& C) const { return C.X >= 0 && C.Y >= 0 && C.Z >= 0 && C.X < Dims.X && C.Y < Dims.Y && C.Z < Dims.Z; }
	FVector3d Center(const FIntVector& C) const { return Origin + FVector3d(C.X, C.Y, C.Z) * H; }
	int32 UnknownAt(const FIntVector& C) const { return InGrid(C) ? CellToUnknown[Linear(C)] : INDEX_NONE; }
};

/** Voxelizes the solid Surface encloses at Resolution cells along its longest side. */
bool BuildSolidGrid(const FSurface& Surface, const McpSpatial::FWindingNumber& Winding, int32 Resolution, FSolidGrid& Out, FString& OutError);

/** Exact Euclidean distance from each unknown's centre to the nearest cell centre outside the solid (cm). */
void DistanceToOutside(const FSolidGrid& Grid, TArray<double>& OutDistance);

/** A mirror of the mesh across a coordinate plane through its centre, when it has one. */
struct FMirror
{
	int32 Axis = INDEX_NONE;            // 0 X, 1 Y, 2 Z; INDEX_NONE: not symmetric
	double Plane = 0.0;                 // the plane's coordinate on Axis
	double Matched = 0.0;               // share of vertices with a mirror image within tolerance
	TArray<int32> Vertex;               // per vertex: its mirror image (itself on the plane), when Axis is set
	TArray<int32> Bone;                 // per bone: its mirror bone (itself on the plane)
	FVector3d Reflect(const FVector3d& P) const
	{
		FVector3d Q = P;
		Q[Axis] = 2.0 * Plane - Q[Axis];
		return Q;
	}
};

/** Finds the mirror plane (X, then Y, then Z through the bounds centre) that maps the most vertices onto vertices. */
FMirror FindMirror(const FSurface& Surface, const FSkeleton& Skeleton, double MinMatched = 0.95);

struct FFitOptions
{
	int32 Resolution = 96;
	double MaxMove = -1.0;            // < 0: the local radius of the solid at the joint
	// A junction (a hip or shoulder where the limb meets the trunk, cut across the limb, is a slice of the trunk): a
	// section less round than this (RMS radius over an equal disk's: 1.3 is a 3:1 ellipse), or over its square times
	// the limb's own section halfway down. Its joint moves onto the limb's axis extended instead, or stays.
	double MaxSectionRatio = 1.3;
	bool bSymmetric = true;
	TArray<FName> Only;               // empty: every joint inside the solid
};

struct FFitResult
{
	TArray<FVector3d> Joints;         // per bone, component space (unchanged where not fitted)
	TArray<double> Moved;             // per bone, cm
	TArray<double> Radius;            // per bone: the medial ball radius at the fitted joint (0 where not fitted)
	TArray<bool> bFitted;
	TArray<bool> bJunction;           // per bone: its cross-section is a slice of the trunk, not a limb's
	TArray<FVector3d> Section;        // per bone: the section's roundness, inscribed radius, and area over the limb's halfway down
	TArray<int32> Unmirrored;         // mirror joints left where they were: the pair cannot be mirrored within both caps, or the
	                                  // joint's nearest image is paired with another joint
	int32 Cells = 0;
};

/** The point nearest S where the balls about A (radius Ra) and B (radius Rb) overlap, within Eps; false when they do not. */
bool NearestInLens(const FVector3d& S, const FVector3d& A, double Ra, const FVector3d& B, double Rb, double Eps, FVector3d& Out);

/** A mirror pair (Bone and Pair, the same bone on the plane) placed in Out as exact mirror images, each within its cap
 *  (Caps) of where it was (From), nearest the average of their fits (Fit); false, Out untouched, when no placement keeps
 *  both caps (the pair lies further from mirror images than the caps together allow). */
bool PlaceMirrorPair(const FMirror& Mirror, int32 Bone, int32 Pair, const TArray<FVector3d>& From, const TArray<double>& Caps, const TArray<FVector3d>& Fit, double Eps,
	TArray<FVector3d>& Out);

/** Every mirror pair among the Listed joints placed in Joints (their fits on entry) by PlaceMirrorPair, one to one: a
 *  pair is two joints each the other's nearest image; a joint whose nearest image is paired with another joint, and
 *  both joints of a pair no placement mirrors within both caps, stay where they were (From) and go to Unmirrored. A
 *  joint placed or kept so is marked in bPaired (its own cap is not applied again); an unfitted side takes its pair's cap. */
void MirrorJoints(const FMirror& Mirror, TFunctionRef<bool(int32 Bone)> Listed, const TArray<bool>& bFitted, const TArray<FVector3d>& From, double Eps, TArray<double>& Caps,
	TArray<FVector3d>& Joints, TArray<bool>& bPaired, TArray<int32>& Unmirrored);

/** Moves each joint inside the solid to the medial axis of its cross-section. */
bool FitSkeleton(const FSurface& Surface, const FSkeleton& Skeleton, const FFitOptions& Options, FFitResult& Out, FString& OutError);

/** Local transforms that put each bone at Joints (component space) while keeping its component rotation. */
TArray<FTransform> LocalsForJoints(const FSkeleton& Skeleton, const TArray<FVector3d>& Joints);

struct FWeightOptions
{
	int32 Resolution = 64;
	int32 MaxInfluences = 4;
	double MinWeight = 0.01;
	int32 MaxIterations = 400;
	double Tolerance = 1e-4;           // ADMM primal and dual residual, in weight
	bool bSymmetric = true;
	TArray<FName> Bones;               // handles; empty: every bone whose joint lies inside the solid
	TArray<FName> Exclude;
};

/** One vertex's influences, strongest first, summing to one. */
struct FInfluence
{
	int32 Bone = INDEX_NONE;
	float Weight = 0.0f;
};

struct FWeightResult
{
	TArray<TArray<FInfluence>> Vertices;
	TArray<int32> Handles;             // the bones that got a weight function
	int32 Unknowns = 0;
	int32 ConstrainedCells = 0;
	int32 DroppedCells = 0;            // cells in pieces of the solid no bone reaches
	int32 Unreached = 0;               // vertices that saw no cell of the solid and took the nearest one
	int32 MaxIterationsUsed = 0;
	double MaxBoundViolation = 0.0;    // of the unconstrained biharmonic solution, before ADMM bounded it
	double MaxResidual = 0.0;
	double FactorSeconds = 0.0;
	double SolveSeconds = 0.0;
	double SymmetryError = -1.0;       // mean |w - mirror w| after mirroring, < 0 when not symmetric
	FMirror Mirror;
};

/** Bounded biharmonic weights for Skeleton over the solid Surface encloses. */
bool SolveWeights(const FSurface& Surface, const FSkeleton& Skeleton, const FWeightOptions& Options, FWeightResult& Out, FString& OutError, FString& OutCode);

struct FSweepOptions
{
	double BendDeg = 60.0;
	double TwistDeg = 45.0;
	double MaxVolumeChange = 0.2;      // share of the bone's region volume a pose may lose or gain
	double MaxFoldShare = 0.005;       // share of the bone's region triangles a pose may turn over
	double MaxStretch = 3.0;           // an edge stretched past this ratio of its rest length is torn
	double MaxTornShare = 0.005;       // share of the bone's region triangles a pose may tear
	int32 MaxNewIntersections = 0;     // crossings a pose may add over the reference pose
	double MinBoneShare = 0.002;       // bones influencing fewer vertices are not swept
	// A skin to measure against (the mesh's own, when a solve replaces it): a bone then passes a rule when it holds
	// the absolute limit or does no worse than the reference does in the same poses (within a small slack).
	const TArray<TArray<FInfluence>>* Reference = nullptr;
	bool bAnatomical = true;           // each bone to the ends of its class's anatomical range (else BendDeg/TwistDeg about any axis)
	// Crossings between the side the bone carries and the rest are the bend closing (skin pressing on skin), which no
	// skin weights avoid; crossings within one side are the surface tearing through itself, which bad weights cause.
	bool bSelfIntersections = true;
	// A triangle the reference pose already has crossing another (overlapping layers the model was built with) is left
	// out of the count: the pose moving an overlap about is not the rig pushing clean surface through itself.
	bool bSkipRestOverlap = false;
	TArray<FName> Bones;               // empty: every weighted bone
	const std::atomic<bool>* Stop = nullptr; // set: the sweep ends where it is, and what it answers is thrown away
};

/** Poses the surface by linear blend skinning through each bone's range and measures every pose. */
TSharedPtr<FJsonObject> SweepDeformation(const FSurface& Surface, const FSkeleton& Skeleton, const TArray<TArray<FInfluence>>& Weights, const FSweepOptions& Options);

struct FAuditOptions
{
	int32 MaxInfluences = 8;
	double LeakShare = 0.01;           // share of vertices whose dominant bone they cannot see through the solid
	double SymmetryTolerance = 0.02;   // mean |w - mirror w| allowed where the mesh is symmetric
	bool bSweep = true;
	FSweepOptions Sweep;
};

/** Rules over a skin: partition, bounds, influences, unweighted, leak, symmetry and the ROM sweep. */
TSharedPtr<FJsonObject> AuditSkin(const FSurface& Surface, const FSkeleton& Skeleton, const TArray<TArray<FInfluence>>& Weights, const FAuditOptions& Options);

/**
 * Anatomical classification of a skeleton's bone tree (deform bones only: those whose joints lie inside the solid,
 * when bInside is given). The hips are the deform root; the subtree carrying most bones is the spine, the subtrees
 * that reach down are legs and the rest are tails. The spine runs to the first bone it branches at (the chest); from
 * there the subtree reaching farthest along the spine is the neck, the others arms (or front legs when the spine
 * lies level). An arm starting with a short bone gets it as a shoulder; the bones a hand branches into are fingers.
 * Along a chain the longest path is taken, so short leaf side bones (twist, corrective) stay out. Sides come from Mirror,
 * or without one from SideChainsWithoutMirror.
 */
TArray<FChain> ClassifyChains(const FSkeleton& Skeleton, const TArray<bool>& bInside, const FMirror& Mirror);

/**
 * Sides for chains a mirror plane did not give one (the mesh is not mirror-exact): limbs hanging in a group from one bone
 * (legs at the hips, shoulders or arms at the chest) split across the axis the groups spread along most, against their
 * group's centre; a chain with no side of its own takes its parent chain's. Body scales the midline tolerance.
 */
void SideChainsWithoutMirror(const FSkeleton& Skeleton, TArray<FChain>& Chains, double Body);

/** Linear blend skinning of Surface under bone component transforms Posed (reference pose in Skeleton). */
void Skin(const FSurface& Surface, const FSkeleton& Skeleton, const TArray<TArray<FInfluence>>& Weights, const TArray<FTransform>& Posed, TArray<FVector3d>& Out);

/** The anatomical range of a joint class, degrees: flexion (about the flexion axis), abduction, twist (about the bone). */
struct FRange
{
	double FlexMin = -20, FlexMax = 20;
	double AbductMin = -20, AbductMax = 20;
	double TwistMin = -10, TwistMax = 10;
	bool bHinge = false;
};
/** Normal ranges by body class (pelvis, abdomen, thorax, neck, head, clavicle, upperarm, forearm, hand, finger, thigh,
 * shank, foot, toe, tail): AAOS human values, or for a four-legged body (bQuadruped) canine goniometry from the
 * standing pose (Jaegger, Marcellin-Little and Levine 2002, Labrador retrievers); anything else a small default. */
FRange RangeFor(const FString& Class, bool bQuadruped = false);

/** A skeleton read as a body: its limbs, each bone's anatomical class and the body's own frame. */
struct FAnatomy
{
	TArray<FChain> Chains;
	FMirror Mirror;
	TArray<bool> bInside;       // per bone: its joint lies inside the solid
	TArray<FString> ClassOf;    // per bone: its class along its chain, empty off every chain (twist and helper bones)
	TArray<int32> SideOf;
	FVector3d Forward = FVector3d::YAxisVector; // the way the feet point
	FVector3d Lateral = FVector3d::XAxisVector; // across the mirror plane
	FVector3d Up = FVector3d::ZAxisVector;
	bool bQuadruped = false;    // the spine lies level and the chest carries legs
};
/** Classifies the skeleton (ClassifyChains) and finds the body frame. False when no spine is found. */
bool ClassifyAnatomy(const FSurface& Surface, const FSkeleton& Skeleton, FAnatomy& Out, FString& OutError);

/** The joint frame of a bone of this class in component space: X along the bone (BoneDir), Z the axis a positive turn
 * flexes it about, so that flexion moves the bone's far end the way the body flexes it. Upright: the thigh, spine,
 * neck and upper arm forward, the shank back, the fingers to the palm, the foot up. Four-legged: the spine, neck and
 * head down, the hip and hock forward, the stifle back, the shoulder back, the elbow forward, the carpus back. */
FQuat FlexFrame(const FAnatomy& Anatomy, const FString& Class, const FVector3d& BoneDir);
} // namespace McpAutoRig
