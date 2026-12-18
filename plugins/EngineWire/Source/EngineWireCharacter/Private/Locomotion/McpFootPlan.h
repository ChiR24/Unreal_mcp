// Copyright (c) 2025 EngineWire Contributors
#pragma once

// compile_foot_lock's plan, made before the solver runs: where each plant holds its point, the path every contact point
// is driven along, and the body over them (the bank into a turn and the pelvis drop the legs' reach needs).

#include "CoreMinimal.h"
#include "Locomotion/McpLocomotionClip.h"
#include "ReferenceSkeleton.h"

class UAnimSequence;
class USkeletalMesh;

namespace McpLocomotion
{
/** Component to world per key: the carried, ground-riding capsule of an in-place clip, or identity under root motion. A
 *  looping clip's next cycle starts where this one ends (Cycle: its end relative to its start). */
struct FWorldFrames
{
	TArray<FTransform> Key;
	FTransform Cycle;
	FTransform At(int32 K, int32 C) const;
};

/** What the plan reads: the clip's keys and how they ride the world, and the source's plants as the oracle read them. */
struct FFootInput
{
	FBodyFrame Body;
	TArray<FName> Points;                 // ankle then ball of every limb, as the clip read them
	TArray<int32> PointBone, PointLimb;
	TArray<TArray<FTransform>> Pose;      // per key, per bone, component space
	FWorldFrames Frames;
	FGround Ground;                       // the ground asked for, climbing the way the clip travels
	FCarry Carry;
	FTrigger Trigger;
	bool bLoop = true;
	bool bRootMotion = false;
	double Dt = 0.0;                      // the key step
	double Length = 0.0;
	double FineDt = 0.0;                  // the oracle's sample step
	TArray<TArray<bool>> Contact;         // the source's plants, per point, per oracle sample
	TArray<TArray<FVector3d>> Seen;       // the source's points carried over flat ground, per oracle sample
	TArray<double> Rest;                  // each point's rest height over the ground
	double BlendIn = 0.06, BlendOut = 0.12;
	bool bBank = true;
	double MaxBankDeg = 30.0;
};

/** One plant held: its point, its span (T1 past the clip's end across a loop's wrap), where it holds the point, how its
 *  foot was placed off where it landed, and how that foot stands turned on its ground. */
struct FHold
{
	int32 Point = 0;
	int32 First = 0;
	double T0 = 0.0, T1 = 0.0;
	FVector3d At = FVector3d::ZeroVector;
	FVector2D Shift = FVector2D::ZeroVector;
	FQuat Pitch = FQuat::Identity;
	int32 Stance = INDEX_NONE;            // the hold that first took the foot
};

/** The bones the solve moves: the pelvis (the ankles' common ancestor), the top of the trunk, each ankle's hip and the
 *  leg's hip-to-ankle length in the reference pose. */
struct FLegs
{
	int32 Pelvis = 0;
	int32 Top = 0;
	TArray<int32> HipOf;                  // per point; INDEX_NONE for a ball
	TArray<double> LegLength;
};
FLegs FindLegs(const FReferenceSkeleton& Ref, const FFootInput& In);

struct FFootPlan
{
	TArray<FHold> Holds;
	TArray<TArray<FVector3d>> World;      // per point, per key: the animation carried on the ground asked for
	TArray<TArray<FVector3d>> Target;     // where each point is driven, world
	TArray<TArray<double>> Weight;        // how hard it is held, 0 to 1
	TArray<double> Bank;                  // degrees, per key
	TArray<double> Drop;                  // the pelvis offset, per key
	TArray<TArray<FTransform>> Input;     // the solve's input pose: the trunk rolled and dropped
	int32 Stretched = 0;                  // holds stretched over a plant they did not cover
};

/** The holds of every plant, each foot placed whole on its ground. */
TArray<FHold> PlaceHolds(const FFootInput& In);

/** The targets from the holds; then each hold stretched over the plant its own target makes (the oracle's trigger read
 *  on the targets, on the ground asked for) and the targets made again, until no hold changes. */
void PlanTargets(const FFootInput& In, FFootPlan& Plan);

/** Each hold stretched over every plant of Contact (per point, a sample every Dt) that meets it; true when one changed. */
bool StretchHolds(const FFootInput& In, FFootPlan& Plan, const TArray<TArray<bool>>& Contact, double Dt);

/** The bank and the pelvis drop, and the solve's input pose from them. */
void PlanBody(const FFootInput& In, const FLegs& Legs, FFootPlan& Plan);

/** The roll of the trunk about Forward, degrees: the angle of pelvis-to-top in the plane across the body. */
double TrunkRollDeg(const FVector3d& Pelvis, const FVector3d& Top, const FVector2D& Forward);

/** The solve: an IK Rig named for RigPath (the Full Body IK solver from the pelvis, one goal per foot on its ankle), made
 *  in the transient package for the caller to move there, run over every key of the plan's input pose by the
 *  EngineWireFullBodyIK module's solver (McpRigSolvers.h), the only one linking the IK Rig. Output is per key, per bone,
 *  component space. */
struct FSolved
{
	UObject* Rig = nullptr;               // the IK Rig made, in the transient package until it is moved to its path
	TArray<TArray<FTransform>> Output;
	int32 Goals = 0;
	double Residual = 0.0;                // the farthest a fully held point ends from its target, cm
	int32 Point = INDEX_NONE, Key = INDEX_NONE;
	FString Error, Code;
};
bool SolveFootLock(USkeletalMesh* Mesh, const FFootInput& In, const FLegs& Legs, const FFootPlan& Plan, int32 Iterations, const FString& RigPath, FSolved& Out);

/** The farthest the written clip may lie from the solve at its keys, cm: what physics animation allows its bake. */
constexpr double MaxFootWriteError = 0.05;

/** A foot lock made and proven, not yet at its paths: the clip and the rig staged in the transient package. */
struct FFootBake
{
	UAnimSequence* Clip = nullptr;
	FSolved Solved;
	FClipAudit After;                     // the oracle over the written clip
	int32 Rounds = 0;
	double WriteError = 0.0;              // the farthest the clip read back at its keys lies from the solve, cm
	FString Error, Code;
};
/** The plan, the solve (Iterations, its rig named for RigPath) and Source's copy written at KeyRate and proven with Prove;
 *  a hold the written clip's own plants reach past is stretched over them and all made again, three rounds at most. False
 *  (Out.Error, Out.Code: FRAME_RATE_REFUSED when the engine holds another rate or length) with nothing kept. */
bool BakeFootLock(UAnimSequence* Source, USkeletalMesh* Mesh, const FFootInput& In, const FLegs& Legs, FFootPlan& Plan, const FAuditOptions& Prove, int32 KeyRate,
	int32 Iterations, const FString& RigPath, FFootBake& Out);
/** The bake's clip moved to OutputPath and its rig to RigPath, each over what is there, and saved. Result gets
 *  animationPath, seconds, replaced, ikRigPath or ikRigError, ikRigReplaced and saved. False when the clip cannot be placed: both
 *  are then dropped and the paths keep what they had. */
bool PlaceFootLock(FFootBake& Bake, UAnimSequence* Source, const FString& OutputPath, const FString& RigPath, const TSharedPtr<FJsonObject>& Result, FString& OutError,
	FString& OutCode);
} // namespace McpLocomotion
