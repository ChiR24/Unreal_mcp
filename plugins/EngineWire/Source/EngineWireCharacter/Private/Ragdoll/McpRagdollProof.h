// Copyright (c) 2025 EngineWire Contributors
#pragma once

// compile_ragdoll's asset writer (McpRagdollWrite) and prove_ragdoll's pieces: the physics asset read as capsules and
// joints, the five headless Chaos scenarios and the get-up roll test, and the proof that runs them (McpRagdollShapes,
// McpRagdollScenario, McpRagdollGetUp, McpRagdollProve).

#include "CoreMinimal.h"
#include "Ragdoll/McpRagdoll.h"
#include "Rig/McpAutoRig.h"

class FJsonObject;
class FJsonValue;
class UPackage;
class UPhysicsAsset;
class USkeletalMesh;
class USkeletalMeshComponent;
class UWorld;
struct FBodyInstance;
struct FConstraintInstance;

namespace McpAutoRig
{
struct FTarget;
}

namespace McpRagdoll
{
constexpr double StandardGravity = 980.0; // cm/s2

/** compile_ragdoll's physics asset written into Package from the compiled bodies, joints and profiles, a row for each
 *  body and joint. */
UPhysicsAsset* WriteRagdoll(const McpAutoRig::FTarget& T, const FCompiled& Compiled, const TArray<FJoint>& Joints, const TArray<FProfile>& Profiles, UPackage* Package,
	TArray<TSharedPtr<FJsonValue>>& BodyRows, TArray<TSharedPtr<FJsonValue>>& JointRows);
/** How the body lies read from the pelvis (the belly's direction in its frame), and the get-up for each. */
TSharedPtr<FJsonObject> GetUpTable(const McpAutoRig::FTarget& T, const FCompiled& Compiled);

/** A body's collision shapes as capsules (a sphere is one with no length; a tapered capsule is the straight capsule of
 *  mean radius Chaos builds for it) in component space at the reference pose. */
struct FShape
{
	FVector3d A, B;
	double Radius = 0.0;
};

struct FAssetBody
{
	FName Bone;
	int32 BoneIndex = INDEX_NONE;
	TArray<FShape> Shapes;
	int32 Unchecked = 0; // boxes and convexes, not measured as capsules
};
TArray<FAssetBody> ReadBodies(const UPhysicsAsset& Asset, const McpAutoRig::FSkeleton& Skeleton);
/** The least gap between two bodies' shapes, cm (negative: they overlap that deep). */
double BodyGap(const FAssetBody& X, const FAssetBody& Y);

struct FProofInput
{
	USkeletalMesh* Mesh = nullptr;
	UPhysicsAsset* Asset = nullptr;
	McpAutoRig::FSkeleton Skeleton;
	McpAutoRig::FAnatomy Anatomy;
	double Speed = 300.0;          // cm/s the hit gives the body it lands on
	double Seconds = 3.0;
	double Dt = 1.0 / 60.0;
	double MaxPenetration = 0.25;  // cm
	double MaxEnergyRatio = 3.5;
	double MaxDetachment = 2.5;    // cm
	double HingeTolerance = 5.0;   // degrees past extension
	double AccordionDeg = 10.0;    // past a limit, two joints in a row
	double RollSeconds = 2.0;
	int32 PositionIterations = 0;  // the preview component's; 0: the body tree's diameter in joints, at least 8
};
FProofInput ReadProof(const TSharedPtr<FJsonObject>& Payload);

/** A joint's rotation from its parent's frame to its child's: twist about the frame's X and the swing's angles about Z
 *  (swing 1) and Y (swing 2), degrees. */
FVector3d SwingTwist(const FQuat& Relative);
/** How far past its limits a joint is now, degrees (0 inside them; a free motion has none). */
double PastLimits(const FConstraintInstance& C, const FQuat& Relative, const TCHAR** OutAxis = nullptr);

/** One joint of the asset as the proof reads it, with a hinge's anatomical flexion carried in its bones' frames. */
struct FJointRead
{
	int32 Child = INDEX_NONE, Parent = INDEX_NONE;
	FTransform Frame1, Frame2;
	const FConstraintInstance* Instance = nullptr;
	int32 Chain = INDEX_NONE, Along = INDEX_NONE; // which anatomy chain the child bone is on, and where
	bool bHinge = false;
	double ExtensionLimit = 0.0;                           // the hinge's most extended flexion, degrees
	FVector3d FlexAxisInParent = FVector3d::ZAxisVector;
	FVector3d ChildDirInChild = FVector3d::XAxisVector;   // the child segment's direction, in its bone's frame
	FVector3d ParentDirInParent = FVector3d::XAxisVector; // the parent segment's, in its bone's frame
	double RestBend = 0.0;                                 // the bend between them in the reference pose, degrees
};
/** The asset's joints; Joined gets the body pairs a joint keeps from colliding. */
TArray<FJointRead> ReadJoints(const FProofInput& In, const TArray<FAssetBody>& Bodies, TSet<TPair<int32, int32>>& Joined);

/** The body's frame for the proof: the way its belly faces, its pelvis body, its trunk and limb bodies. */
struct FTrunk
{
	FVector3d Belly = FVector3d::ZeroVector;
	int32 Pelvis = 0;
	TArray<int32> Trunk, Limbs;
	FVector3d BellyInPelvis = FVector3d::ZeroVector, LateralInPelvis = FVector3d::ZeroVector;
};
FTrunk ReadTrunk(const FProofInput& In, const TArray<FAssetBody>& Bodies);

/** One scenario: how the body is placed (its belly turned to the floor or not, how high its lowest point is), and the
 *  hit given on the first step. */
struct FScenario
{
	const TCHAR* Name;
	const TCHAR* What;
	double Lift;        // cm from the floor to the body's lowest point
	bool bOnFront;      // turned so its belly faces the floor
	FVector3d HitFrom;  // component space, zero for none
	const TCHAR* Zone;  // the classes the hit lands on
};

/** What a scenario broke. */
struct FScenarioTally
{
	bool bExploded = false, bDetached = false, bInverted = false, bFolded = false, bTrap = false;
};

/** The scene a scenario runs in, as the get-up test sees it. */
struct FSimBody
{
	USkeletalMeshComponent* Comp = nullptr;
	UWorld* World = nullptr;
	FBodyInstance* At(int32 K) const;
};

/** A scenario stepped at Dt: its row, and what it broke. False (OutError) when the preview world could not make it. */
bool RunScenario(const FProofInput& In, const TArray<FAssetBody>& Bodies, const TArray<FJointRead>& Joints, const FTrunk& Trunk, int32 Iterations,
	const FScenario& S, TSharedPtr<FJsonObject>& Row, FScenarioTally& Tally, FString& OutError);

/** How the settled body lies, read from the pelvis; true when the get-up table meets that lie with a roll first (a biped
 *  on its side, a four-legged body on its back), with the axis the roll turns the body about. */
bool ReadLie(const FProofInput& In, const FTrunk& Trunk, const FSimBody& Sim, FString& OutLies, FVector3d& OutRollAxis);

/** The get-up roll: the whole body set rolling over its leading edge toward the lie the table wants and simulated on;
 *  true when a frame of it gets there. */
struct FRoll
{
	FString RolledTo;
	double Speed = 0.0, Turned = 0.0;
};
bool RollOut(const FProofInput& In, const TArray<FAssetBody>& Bodies, const FTrunk& Trunk, const FSimBody& Sim, const FVector3d& RollAxis, FRoll& Out);

/** Runs the five scenarios and the rest checks; Proof gets the rules and a row per scenario. */
bool Prove(const FProofInput& In, const TSharedPtr<FJsonObject>& Proof, FString& OutError);
} // namespace McpRagdoll
