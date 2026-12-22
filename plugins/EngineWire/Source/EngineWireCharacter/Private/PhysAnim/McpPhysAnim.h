// Copyright (c) 2025 EngineWire Contributors
#pragma once

// Physics-driven animation (anim_physics): a clip played through the engine's physical animation
// component over a physics asset, every body below the kept one simulated and driven to the clip by its profile's
// acceleration drive, hits given as impulses, and the result baked into a new sequence. A drive is a damped spring
// x'' = -wn^2 x - 2 z wn x' on the body's angular error; the solver steps it at Dt, so it is held to the Jury bound
// wn Dt <= 2(sqrt(z^2+1) - z) with the scale the component puts on its strengths counted (Ragdoll/McpRagdoll.h's
// FDriveScale), and pulled to nine tenths of it, z kept, when it is past it.

#include "CoreMinimal.h"
#include "PhysicsEngine/PhysicalAnimationComponent.h"

class FJsonObject;
class FJsonValue;
class UAnimSequence;
class UPhysicsAsset;
class USkeletalMesh;
class USkeletalMeshComponent;

namespace McpPhysAnim
{
/** One body's drive as the solver sees it. */
struct FDrive
{
	int32 Body = INDEX_NONE;          // in the physics asset
	FName Bone;
	FPhysicalAnimationData Data;      // as written to the component (pulled inside the bound when clamped)
	double OmegaN = 0.0, Zeta = 0.0;  // the mode the drive gives its subtree, rad/s and ratio (scales and load counted)
	double Load = 1.0;                // the subtree's composite inertia over the body's own (McpRagdoll::SubtreeLoad)
	double LocalOmega = 0.0;          // the drive on the body alone, rad/s
	double Margin = 0.0;              // wn Dt over the bound at its z: past it above 1
	bool bClamped = false;
	double UsedOmegaN = 0.0;
};

/** The drives of Profile on every body of Asset below the kept bone (Keep, a body bone; the bodies it and its ancestors
 *  hold stay kinematic), each read as the mode it gives its subtree: Loads (per body of Asset; empty for none) divide
 *  the written spring. Undriven gets the simulated bodies the profile has no row for. */
TArray<FDrive> ReadDrives(const UPhysicsAsset& Asset, const USkeletalMesh& Mesh, FName Profile, FName Keep, double Dt, double Strength, bool bClamp,
	const TArray<double>& Loads, TArray<FName>& Undriven);

/** Per body of Asset as Comp made it: its subtree's composite inertia over its own (McpRagdoll::SubtreeLoad). */
TArray<double> BodyLoads(const USkeletalMeshComponent& Comp, const UPhysicsAsset& Asset);

/** Kinetic energy of a body of Mass moving with V and spinning with W (world), its diagonal inertia I in its frame Q. */
double Kinetic(double Mass, const FVector3d& I, const FQuat& Q, const FVector3d& V, const FVector3d& W);
/** The angular velocity that turns A into B over Dt (world). */
FVector3d Spin(const FQuat& A, const FQuat& B, double Dt);

/** The 2% settling time (s) of the discrete drive at step Dt after an impulse: the last step its error is above 2% of
 *  its peak, stepped as the bound assumes (symplectic Euler). */
double SettlingTime(double OmegaN, double Zeta, double Dt);

/** The driven body bone nearest along the trunk (Keep to the highest driven bone, in Pose) to the fraction At of its
 *  length: where a default hit lands. */
FName TrunkBone(const FReferenceSkeleton& Ref, const TArray<FTransform>& Pose, FName Keep, const TArray<FDrive>& Drives, double At);

/** SettlingTime at Dt where the stepped spring is stable there, else of the continuous mode (Chaos's implicit solve). */
double ModeSettling(double OmegaN, double Zeta, double Dt);

/** A hit: an impulse on the body of Bone at Time, from the direction From (component space), giving it Speed. */
struct FHit
{
	FName Bone;
	FVector3d From = FVector3d::YAxisVector;
	double Speed = 300.0;
	double Time = 0.0;
	int32 Body = INDEX_NONE;
};

struct FBakeInput
{
	UAnimSequence* Sequence = nullptr;
	USkeletalMesh* Mesh = nullptr;
	UPhysicsAsset* Asset = nullptr;
	FName Keep;                        // the bone whose body and those above it follow the clip
	FName Profile;
	double SolverDt = 1.0 / 60.0;      // the step the drives are judged at
	bool bClamp = true;
	TArray<FHit> Hits;
	TArray<TArray<FTransform>> Animated; // per key, per bone, component space
	double Dt = 1.0 / 60.0;
	double Strength = 1.0;             // the component's strength multiplier (strengths and damping alike)
	bool bFloor = true;
	bool bWrap = false;                // the clip comes round again past its end
	int32 PositionIterations = 0;      // 0: the asset's
};

/** What the simulation gave, per key. */
struct FBakeOutput
{
	TArray<FDrive> Drives;             // read with the loads of the bodies the scene made
	TArray<FName> Undriven;
	TArray<TArray<FTransform>> Pose;   // per key, per bone, component space
	TArray<double> Deviation;          // RMS of the driven bodies' rotation from the clip's, per key, degrees
	TArray<double> DriveDeviation;     // each driven body's mean rotation from the clip's over the bake, degrees
	TArray<TArray<double>> BodyDeviation; // per key, per drive, that rotation
	TArray<double> ClipPastLimits;     // how far the clip itself bends each driven body's joint past its limits, degrees
	TArray<double> Energy;             // kinetic energy of the simulated bodies, per key, kg cm2/s2
	TArray<double> AnimatedEnergy;     // the same bodies moved as the clip moves them
	TArray<double> PastLimits;         // the worst joint past its limits, per key, degrees
	TArray<FName> PastJoint;
	double SimulatedMass = 0.0;        // kg
	double HitEnergy = 0.0;            // what the hits gave, kg cm2/s2
	double GravityEnergy = 0.0;        // the most potential energy the bodies gave up below where the clip holds them
	double StartBodyDeg = 0.0, StartBodyCm = 0.0, StartMeshDeg = 0.0; // the bodies and the mesh at the first key against the clip
	bool bNaN = false;
	int32 NaNKey = INDEX_NONE;
	FString Error, Code;
};
bool Simulate(const FBakeInput& In, FBakeOutput& Out);

/** The stretch of In.Sequence a bake at Rate covers, from the payload's seconds: OutKeys keys at In.Dt. A looping clip
 *  comes round past its end (In.bWrap) unless its root ends away from where it starts: that one plays once, and a bake
 *  past its end is ROOT_MOTION_LOOP. Past McpLocomotion::MaxBakeKeys keys is TOO_MANY_KEYS. False with the refusal. */
bool ReadSpan(const TSharedPtr<FJsonObject>& Payload, FBakeInput& In, int32 Rate, double& OutSeconds, int32& OutKeys, FString& OutError, FString& OutCode);
/** In.Hits: the payload's hits, or one from the front at three tenths of Seconds on the trunk among Driven. Each needs a
 *  body (BONE_NOT_FOUND) that simulates, below In.Keep (BODY_NOT_SIMULATED). False with the refusal. */
bool ReadHits(const TSharedPtr<FJsonObject>& Payload, FBakeInput& In, const TArray<FDrive>& Driven, double Seconds, FString& OutError, FString& OutCode);
/** Out's pose baked at Rate into a copy of In.Sequence staged in the transient package, its frame rate and length read
 *  back (FRAME_RATE_REFUSED, nothing kept, when the engine holds others), its keys against the pose (OutWriteError, cm),
 *  then moved to OutputPath over the sequence there and saved when bSave. Result gets animationPath, seconds, replaced
 *  and saved. False with the refusal; the previous output is then as it was. */
bool WriteBake(const FBakeInput& In, const FBakeOutput& Out, int32 Rate, const FString& OutputPath, bool bSave, double& OutWriteError, const TSharedPtr<FJsonObject>& Result,
	FString& OutError, FString& OutCode);

/** The rules over a bake: Result gets the rows, and true when every rule passes. */
struct FRuleLimits
{
	double MaxEnergyRatio = 3.5;
	double HingeTolerance = 5.0;     // degrees past a joint's limits
	double RecoveryTolerance = 3.0;  // degrees above the pre-hit baseline
	double RecoveryFactor = 3.0;     // times the predicted settling time, plus 0.1 s
	double MaxTracking = 0.0;        // degrees of RMS deviation outside hits; 0: measured only
	double MaxWriteError = 0.05;     // cm the written clip may differ from the simulated pose
};
/** Calm is the same bake without hits (the hits' effect is measured against it). */
bool Judge(const FBakeInput& In, const FBakeOutput& Out, const FBakeOutput& Calm, const FRuleLimits& L, double WriteError, const TSharedPtr<FJsonObject>& Result);

/** A row per drive; Deviation (when given, one per drive) is its body's mean rotation from the clip's. */
TArray<TSharedPtr<FJsonValue>> DriveRows(const TArray<FDrive>& Drives, double Dt, const TArray<double>& Deviation, const TArray<double>& ClipPast);
} // namespace McpPhysAnim

class UEngineWireSubsystem;
class FMcpBridgeWebSocket;
namespace McpPhysAnim
{
/** animation_physics compile_physics_animation. */
bool HandleCompilePhysicsAnimation(UEngineWireSubsystem& Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpPhysAnim
