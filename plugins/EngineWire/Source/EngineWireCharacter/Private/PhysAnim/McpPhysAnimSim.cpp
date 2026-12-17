// Copyright (c) 2025 EngineWire Contributors
//
// compile_physics_animation's simulation: the mesh with its physics asset in a headless preview world (FPreviewScene with
// its own Chaos scene), playing the clip in single-node mode; the kept body and those above it follow the clip
// kinematically, every body below it simulates, and the engine's physical animation component drives each to the
// clip's pose (its own tick, after the mesh's, sets the kinematic targets the drives pull toward). Each step the clip is
// set to the step's time, the hits due are given and the world is stepped once at Dt. A simulated body's bone is read
// from the body; a bone without one carries the clip's local pose from its parent, as the component's own blend does at
// full weight. Read every step: a NaN, the kinetic energy beside the clip's own (the same bodies moved as it moves
// them), the driven bodies' rotation away from the clip's, and how far a joint is past its limits beyond the clip's own.

#include "PhysAnim/McpPhysAnim.h"
#include "Locomotion/McpLocomotionClip.h"
#include "Ragdoll/McpRagdoll.h"
#include "Ragdoll/McpRagdollProof.h"

#include "Animation/AnimSequence.h"
#include "Components/BoxComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/CollisionProfile.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "PhysicsEngine/BodyInstance.h"
#include "PhysicsEngine/ConstraintInstance.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "PhysicsEngine/PhysicsConstraintTemplate.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include MCP_SKELETAL_BODY_SETUP_HEADER
#include "PreviewScene.h"
#include "UObject/Package.h"

namespace McpPhysAnim
{
namespace
{
struct FBody
{
	int32 Bone = INDEX_NONE;
	FBodyInstance* Instance = nullptr;
	bool bSimulated = false;
	double Mass = 0.0;
	FVector3d Inertia = FVector3d::ZeroVector;
	FVector3d ComLocal = FVector3d::ZeroVector;
};

struct FLimitJoint
{
	int32 Child = INDEX_NONE, Parent = INDEX_NONE; // indices into the body list
	FTransform Frame1, Frame2;
	const FConstraintInstance* Instance = nullptr;
};

double Past(const FLimitJoint& J, const FQuat& Child, const FQuat& Parent)
{
	return McpRagdoll::PastLimits(*J.Instance, (Parent * J.Frame2.GetRotation()).Inverse() * (Child * J.Frame1.GetRotation()));
}
} // namespace

bool Simulate(const FBakeInput& In, FBakeOutput& Out)
{
	const FReferenceSkeleton& Ref = In.Mesh->GetRefSkeleton();
	const int32 NK = In.Animated.Num(), NBone = Ref.GetNum();
	FPreviewScene Scene(FPreviewScene::ConstructionValues().SetCreatePhysicsScene(true).ShouldSimulatePhysics(true).AllowAudioPlayback(false));
	UWorld* World = Scene.GetWorld();
	UBoxComponent* Floor = nullptr;
	if (In.bFloor)
	{
		Floor = NewObject<UBoxComponent>(GetTransientPackage(), NAME_None, RF_Transient);
		Floor->SetBoxExtent(FVector(50000.0, 50000.0, 100.0));
		Floor->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
		Floor->SetMobility(EComponentMobility::Static);
		Scene.AddComponent(Floor, FTransform(FVector(0.0, 0.0, -100.0)));
	}
	USkeletalMeshComponent* Comp = NewObject<USkeletalMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
	Comp->SetSkeletalMesh(In.Mesh);
	Comp->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
	Comp->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
	Comp->SetCollisionObjectType(ECC_PhysicsBody);
	Comp->SetCollisionResponseToAllChannels(ECR_Block);
	Scene.AddComponent(Comp, FTransform::Identity);
	// The single-node instance is made once the mesh is registered: set before, the clip never reaches it.
	Comp->SetAnimationMode(EAnimationMode::AnimationSingleNode);
	Comp->SetAnimation(In.Sequence);
	Comp->SetPhysicsAsset(In.Asset, true);
	// One pose buffer: the drives read the pose this step evaluated, not the one before it.
	Comp->SetComponentSpaceTransformsDoubleBuffering(false);
	// The first key's pose, and the bodies made at it.
	Comp->Stop();
	Comp->SetPosition(0.f, false);
	Comp->TickAnimation(0.f, false);
	Comp->RefreshBoneTransforms();
	Comp->RecreatePhysicsState();
	if (Comp->Bodies.Num() != In.Asset->SkeletalBodySetups.Num())
	{
		Out.Error = FString::Printf(TEXT("the preview world made %d of %s's %d bodies"), Comp->Bodies.Num(), *In.Asset->GetName(), In.Asset->SkeletalBodySetups.Num());
		Out.Code = TEXT("SIMULATION_FAILED");
		Scene.RemoveComponent(Comp);
		if (Floor) Scene.RemoveComponent(Floor);
		return false;
	}
#if MCP_HAS_BODY_ITERATION_OVERRIDE
	if (In.PositionIterations > 0)
	{
		for (FBodyInstance* BI : Comp->Bodies)
		{
			if (!BI) continue;
			BI->SetOverrideIterationCounts(true);
			BI->SetPositionSolverIterationCount(static_cast<uint8>(In.PositionIterations));
		}
	}
#endif
	Comp->SetAllBodiesBelowSimulatePhysics(In.Keep, true, false);

	TArray<FBody> Bodies;
	TArray<int32> BodyOfBone;
	BodyOfBone.Init(INDEX_NONE, NBone);
	for (int32 K = 0; K < Comp->Bodies.Num(); ++K)
	{
		FBody B;
		B.Instance = Comp->Bodies[K];
		B.Bone = B.Instance ? Ref.FindBoneIndex(In.Asset->SkeletalBodySetups[K]->BoneName) : INDEX_NONE;
		if (B.Bone != INDEX_NONE)
		{
			B.bSimulated = B.Instance->IsInstanceSimulatingPhysics();
			B.Mass = B.Instance->GetBodyMass();
			B.Inertia = B.Instance->GetBodyInertiaTensor();
			B.ComLocal = B.Instance->GetUnrealWorldTransform().InverseTransformPosition(B.Instance->GetCOMPosition());
			BodyOfBone[B.Bone] = K;
			if (B.bSimulated) Out.SimulatedMass += B.Mass;
		}
		Bodies.Add(B);
	}
	// The drives read with each body's load, from the bodies Chaos made.
	Out.Drives = ReadDrives(*In.Asset, *In.Mesh, In.Profile, In.Keep, In.SolverDt, In.Strength, In.bClamp, BodyLoads(*Comp, *In.Asset), Out.Undriven);
	if (Out.Drives.IsEmpty())
	{
		Out.Error = FString::Printf(TEXT("No body of %s below %s has the physical animation profile %s"), *In.Asset->GetName(), *In.Keep.ToString(), *In.Profile.ToString());
		Out.Code = TEXT("PROFILE_NOT_FOUND");
		Scene.RemoveComponent(Comp);
		if (Floor) Scene.RemoveComponent(Floor);
		return false;
	}
	UPhysicalAnimationComponent* Drives = NewObject<UPhysicalAnimationComponent>(GetTransientPackage(), NAME_None, RF_Transient);
	Scene.AddComponent(Drives, FTransform::Identity);
	Drives->SetSkeletalMeshComponent(Comp);
	Drives->SetStrengthMultiplyer(static_cast<float>(In.Strength));
	for (const FDrive& D : Out.Drives) Drives->ApplyPhysicalAnimationSettings(D.Bone, D.Data);
	Comp->WakeAllRigidBodies();
	// The drives made now, at the first key's pose (the component defers them to its tick).
	Drives->TickComponent(0.f, LEVELTICK_All, nullptr);
	// The start checked: the bodies made at the clip's first key, and the mesh's own pose there.
	for (const FBody& B : Bodies)
	{
		if (B.Bone == INDEX_NONE) continue;
		const FTransform& Clip = In.Animated[0][B.Bone];
		const FTransform Body = B.Instance->GetUnrealWorldTransform();
		const FTransform Mesh = Comp->GetComponentSpaceTransforms()[B.Bone];
		Out.StartBodyDeg = FMath::Max(Out.StartBodyDeg, FMath::RadiansToDegrees(Body.GetRotation().AngularDistance(Clip.GetRotation())));
		Out.StartBodyCm = FMath::Max(Out.StartBodyCm, FVector3d::Dist(Body.GetLocation(), Clip.GetLocation()));
		Out.StartMeshDeg = FMath::Max(Out.StartMeshDeg, FMath::RadiansToDegrees(Mesh.GetRotation().AngularDistance(Clip.GetRotation())));
	}
	TArray<FLimitJoint> Limits;
	for (const UPhysicsConstraintTemplate* Template : In.Asset->ConstraintSetup)
	{
		if (!Template) continue;
		FLimitJoint J;
		J.Instance = &Template->DefaultInstance;
		J.Child = In.Asset->FindBodyIndex(J.Instance->ConstraintBone1);
		J.Parent = In.Asset->FindBodyIndex(J.Instance->ConstraintBone2);
		if (!Bodies.IsValidIndex(J.Child) || !Bodies.IsValidIndex(J.Parent) || !Bodies[J.Child].bSimulated) continue;
		J.Frame1 = J.Instance->GetRefFrame(EConstraintFrame::Frame1);
		J.Frame2 = J.Instance->GetRefFrame(EConstraintFrame::Frame2);
		Limits.Add(J);
	}
	TArray<int32> DrivenBones;
	TMap<int32, int32> DriveOfBone;
	for (const FDrive& D : Out.Drives) DriveOfBone.Add(Ref.FindBoneIndex(D.Bone), DrivenBones.Add(Ref.FindBoneIndex(D.Bone)));

	Out.Pose.SetNum(NK);
	Out.Deviation.Init(0.0, NK);
	Out.Energy.Init(0.0, NK);
	Out.AnimatedEnergy.Init(0.0, NK);
	Out.PastLimits.Init(0.0, NK);
	Out.PastJoint.Init(NAME_None, NK);
	Out.DriveDeviation.Init(0.0, Out.Drives.Num());
	Out.BodyDeviation.SetNum(NK);
	for (TArray<double>& Row : Out.BodyDeviation) Row.Init(0.0, Out.Drives.Num());
	Out.ClipPastLimits.Init(0.0, Out.Drives.Num());
	TArray<FTransform> Last;
	for (int32 K = 0; K < NK; ++K)
	{
		const double Time = K * In.Dt;
		const TArray<FTransform>& A = In.Animated[K];
		if (K > 0)
		{
			// The step's pose, the kinematic bodies moved to it and the drives' targets set from it, in the order the
			// mesh's tick and then the component's (its prerequisite) would; the world's own ticks repeat them unchanged.
			Comp->SetPosition(static_cast<float>(McpLocomotion::ClipTime(Time, In.Sequence->GetPlayLength(), In.bWrap)), false);
			Comp->TickAnimation(0.f, false);
			Comp->RefreshBoneTransforms();
			Comp->UpdateKinematicBonesToAnim(Comp->GetComponentSpaceTransforms(), ETeleportType::None, false, EAllowKinematicDeferral::DisallowDeferral);
			Drives->TickComponent(static_cast<float>(In.Dt), LEVELTICK_All, nullptr);
			for (const FHit& H : In.Hits)
			{
				if (H.Time > Time - In.Dt + 1e-9 && H.Time <= Time + 1e-9 && Bodies.IsValidIndex(H.Body) && Bodies[H.Body].Instance)
				{
					Bodies[H.Body].Instance->AddImpulse(-H.From * (Bodies[H.Body].Mass * H.Speed), false);
					Out.HitEnergy += 0.5 * Bodies[H.Body].Mass * H.Speed * H.Speed;
				}
			}
			World->Tick(LEVELTICK_All, In.Dt);
			++GFrameCounter;
		}
		TArray<FTransform>& P = Out.Pose[K];
		P.SetNum(NBone);
		for (int32 B = 0; B < NBone; ++B)
		{
			const int32 Parent = Ref.GetParentIndex(B);
			const int32 Body = BodyOfBone[B];
			if (K > 0 && Body != INDEX_NONE && Bodies[Body].bSimulated)
			{
				FTransform T = Bodies[Body].Instance->GetUnrealWorldTransform();
				if (T.ContainsNaN())
				{
					Out.bNaN = true;
					Out.NaNKey = K;
					break;
				}
				T.SetScale3D(A[B].GetScale3D());
				P[B] = T;
			}
			else
			{
				P[B] = Parent == INDEX_NONE ? A[B] : A[B].GetRelativeTransform(A[Parent]) * P[Parent];
			}
		}
		if (Out.bNaN) break;
		// The driven bodies' rotation from the clip's, each in its parent's frame (the drive's own error).
		double Sum = 0.0;
		int32 Count = 0;
		for (int32 I = 0; I < DrivenBones.Num(); ++I)
		{
			const int32 B = DrivenBones[I];
			const int32 Parent = B != INDEX_NONE ? Ref.GetParentIndex(B) : INDEX_NONE;
			if (Parent == INDEX_NONE) continue;
			const FQuat Sim = P[Parent].GetRotation().Inverse() * P[B].GetRotation();
			const FQuat Clip = A[Parent].GetRotation().Inverse() * A[B].GetRotation();
			const double Deg = FMath::RadiansToDegrees(Sim.AngularDistance(Clip));
			Sum += Deg * Deg;
			++Count;
			Out.DriveDeviation[I] += Deg / FMath::Max(1, NK - 1);
			Out.BodyDeviation[K][I] = Deg;
		}
		Out.Deviation[K] = Count ? FMath::Sqrt(Sum / Count) : 0.0;
		// Kinetic energy, the simulated bodies' and the clip's for the same bodies.
		double KE = 0.0, AnimKE = 0.0, Fallen = 0.0;
		for (const FBody& B : Bodies)
		{
			if (!B.bSimulated || B.Bone == INDEX_NONE) continue;
			const FQuat Q = P[B.Bone].GetRotation();
			if (K > 0) KE += Kinetic(B.Mass, B.Inertia, Q, B.Instance->GetUnrealWorldVelocity(), B.Instance->GetUnrealWorldAngularVelocityInRadians());
			if (K > 0) Fallen += B.Mass * McpRagdoll::StandardGravity * (A[B.Bone].TransformPosition(B.ComLocal).Z - B.Instance->GetCOMPosition().Z);
			if (K > 0)
			{
				const FTransform& Was = In.Animated[K - 1][B.Bone];
				const FVector3d V = (A[B.Bone].TransformPosition(B.ComLocal) - Was.TransformPosition(B.ComLocal)) / In.Dt;
				AnimKE += Kinetic(B.Mass, B.Inertia, A[B.Bone].GetRotation(), V, Spin(Was.GetRotation(), A[B.Bone].GetRotation(), In.Dt));
			}
		}
		if (!FMath::IsFinite(KE))
		{
			Out.bNaN = true;
			Out.NaNKey = K;
			break;
		}
		Out.Energy[K] = KE;
		Out.GravityEnergy = FMath::Max(Out.GravityEnergy, Fallen);
		Out.AnimatedEnergy[K] = AnimKE;
		// Past the limits, beyond what the clip itself bends the joint.
		for (const FLimitJoint& J : Limits)
		{
			const int32 CB = Bodies[J.Child].Bone, PB = Bodies[J.Parent].Bone;
			const double ClipPast = Past(J, A[CB].GetRotation(), A[PB].GetRotation());
			const double Excess = Past(J, P[CB].GetRotation(), P[PB].GetRotation()) - ClipPast;
			if (const int32* At = DriveOfBone.Find(CB)) Out.ClipPastLimits[*At] = FMath::Max(Out.ClipPastLimits[*At], ClipPast);
			if (Excess > Out.PastLimits[K])
			{
				Out.PastLimits[K] = Excess;
				Out.PastJoint[K] = Ref.GetBoneName(CB);
			}
		}
	}
	// The drives' constraints and target actors released while their scene is still there (the component's own
	// BeginDestroy would release them into the scene this preview world has torn down).
	Drives->SetSkeletalMeshComponent(nullptr);
	Scene.RemoveComponent(Drives);
	Scene.RemoveComponent(Comp);
	if (Floor) Scene.RemoveComponent(Floor);
	return true;
}
} // namespace McpPhysAnim
