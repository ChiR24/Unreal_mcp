// Copyright (c) 2025 EngineWire Contributors
#pragma once

// Stylized rigging, on a skeletal mesh's own source surface:
// - Free-form deformation lattices (Sederberg and Parry 1986): a box around part of the mesh holds an l x m x n grid
//   of control points, and a vertex at lattice coordinates (s, t, u) goes to sum B_i(s) B_j(t) B_k(u) P_ijk with B the
//   Bernstein polynomials. The map is linear in the control points, so moving one control point one lattice spacing
//   along one axis is an exact per-vertex offset: one morph target per control point and axis makes the engine's GPU
//   morph blending evaluate the lattice exactly, at any combination of control point moves. The outer layer (or two)
//   of control points stays put when the box holds only part of the mesh, so the surface is C0 (or C1) where it
//   leaves the box (a Bernstein patch's boundary values and first derivatives depend only on those layers).
// - Volume-preserving squash and stretch on a bone chain: its joints mapped by the affine stretch that scales by s along
//   the chain's chord (or its motion) and by 1/sqrt(s) across it, each bone scaled by its own segment's length change
//   sigma along itself and 1/sqrt(sigma) across, so sigma (1/sqrt sigma)^2 = 1 keeps each segment's volume.
// (The co-articulated visemes of the same track are facial acting: Facial/McpFacialActing.h.)
// - A range-of-motion sweep of the whole stylized rig: bones to their limits, lattice control points to their reach
//   and morph targets to full weight, together, skinned on the CPU and tested for faces pushed through each other
//   (BVH triangle tests, McpSpatial::CrossingTriangles).

#include "CoreMinimal.h"

class FJsonObject;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;
class USkeletalMesh;
class UAnimSequence;
struct FReferenceSkeleton;

namespace McpStylized
{
/** The Bernstein basis polynomial C(n, i) x^i (1 - x)^(n - i). */
double Bernstein(int32 N, int32 I, double X);

/** A lattice box: Origin plus s Edge[0] + t Edge[1] + u Edge[2] over s, t, u in [0, 1], Points[a] control points along
 *  edge a (degree Points[a] - 1), Frozen layers held still on each face. */
struct FLattice
{
	FString Name;
	FVector3d Origin = FVector3d::ZeroVector;
	FVector3d Edge[3] = {FVector3d::XAxisVector, FVector3d::YAxisVector, FVector3d::ZAxisVector};
	int32 Points[3] = {4, 4, 4};
	int32 Frozen = 1;
	/** (s, t, u) of P; inside when each is in [0, 1]. Edges are orthogonal. */
	FVector3d Local(const FVector3d& P) const;
	/** One lattice spacing along axis A, in cm. */
	double Spacing(int32 A) const { return Edge[A].Size() / FMath::Max(1, Points[A] - 1); }
	/** The control points that move: (i, j, k) with each index at least Frozen from either end. */
	TArray<FIntVector> Movable() const;
	/** The deformed position of a point at lattice coordinates L, every control point at its rest place plus
	 *  Offset(i, j, k) (null: none), straight from the Bernstein sum. */
	FVector3d Deform(const FVector3d& L, TFunctionRef<FVector3d(const FIntVector&)> Offset) const;
};

/** A box around Points: their principal axes (so a limb at an angle gets a box along it), grown by Padding of each
 *  edge on both sides. */
FLattice FitBox(const TArray<FVector3d>& Points, double Padding);

/** The basis morph of a control point and axis: each vertex's offset when that control point moves one spacing along
 *  that axis (zero outside the box). */
TArray<FVector3f> BasisMorph(const FLattice& L, const TArray<FVector3d>& Rest, const FIntVector& Point, int32 Axis);
/** The morph's name: FFD_<lattice>_<i>_<j>_<k>_<X|Y|Z>. */
FName MorphName(const FLattice& L, const FIntVector& Point, int32 Axis);

/** Random lattice poses (each movable control point up to Reach spacings along each axis) blended from the morph
 *  targets Mesh's rebuild made, against the Bernstein sum evaluated at its render vertices: maxError, the move of any
 *  vertex outside the box, and the move within 2% of the box's faces. */
TSharedPtr<FJsonObject> ProveLattice(USkeletalMesh* Mesh, const FLattice& L, int32 Poses, double Reach);

/** A bone chain from its first bone to its last, each the parent of the next. */
struct FChain
{
	FString Name;
	TArray<int32> Bones;
};
/** Stretches Chain by S along Axis (unit; zero: the chord from its first joint to its last) in one pose. Comp is the
 *  pose in component space, Local the same relative to each parent (both changed). The joints move by the map A that
 *  scales by S along the axis and by S^-Thin across it (Thin 1/2 keeps A's determinant 1; 0 is the naive stretch);
 *  each bone but the last turns with its segment and is scaled by the segment's length change sigma along the local
 *  axis its child lies on and by sigma^-Thin across (at 1/2, sigma (1/sqrt sigma)^2 = 1 keeps its volume); the last
 *  bone keeps its orientation and size, and every other child of a chain bone keeps its size. Parents index each
 *  bone's parent. */
void StretchPose(const TArray<int32>& Parents, const FChain& Chain, double S, const FVector3d& Axis, double Thin, TArray<FTransform>& Local, TArray<FTransform>& Comp);
/** compile_squash_stretch's end: the stretched keys written as a new sequence and read back, a row per chain from
 *  ChainRow (which answers the chain's volume change), the rules and the answer. */
bool FinishSquashStretch(UEngineWireSubsystem& Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket, UAnimSequence* Sequence,
	const FReferenceSkeleton& Ref, int32 Rate, const TArray<TArray<FTransform>>& Local, const TArray<TArray<FTransform>>& Comp, int32 Chains, TFunctionRef<double(int32, const TSharedPtr<FJsonObject>&)> ChainRow);
/** Comp from Local, composed as the engine composes a pose (FTransform multiplication down the hierarchy). */
void ComposePose(const TArray<int32>& Parents, const TArray<FTransform>& Local, TArray<FTransform>& Comp);

bool HandleVerifyStylizedRom(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleCompileSquashStretch(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleCompileStylizedRig(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpStylized
