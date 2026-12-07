// Copyright (c) 2025 EngineWire Contributors
//
// compile_foot_lock's solve: the engine's own Full Body IK. An IK Rig on the mesh carries the FBIK solver from the pelvis
// and one goal per foot, on its ankle, with position and rotation: the ball is the foot's child, so the foot's transform
// puts it, and a second goal on it would only fight the first. The ankle holds the animation's foot orientation, turned by
// the least rotation that takes its ankle-to-ball onto the targets'. The pelvis is pinned to its input (dropped for
// reach, banked): the solver bends the legs and keeps it.

#include "Locomotion/McpFootPlan.h"

#if MCP_HAS_FBIK
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "EditorAssetLibrary.h"
#include "Engine/SkeletalMesh.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPPaths.h"
#include "Rig/IKRigDefinition.h"
#include "Rig/IKRigProcessor.h"
#include "Rig/Solvers/IKRigFullBodyIK.h"
#include "RigEditor/IKRigController.h"
#include "UObject/Package.h"

namespace McpLocomotion
{
bool SolveFootLock(USkeletalMesh* Mesh, const FFootInput& In, const FLegs& Legs, const FFootPlan& Plan, int32 Iterations, const FString& RigPath, FSolved& Out)
{
	const FReferenceSkeleton& Ref = Mesh->GetRefSkeleton();
	const int32 NB = Ref.GetNum(), NP = In.Points.Num(), NK = In.Pose.Num();
	if (UObject* Old = McpLoadAsset(RigPath)) UEditorAssetLibrary::DeleteLoadedAsset(Old);
	UPackage* Package = McpCreatePackageForNewAsset(RigPath, Out.Error, Out.Code);
	if (!Package) return false;
	UIKRigDefinition* Rig = NewObject<UIKRigDefinition>(Package, FName(*FPaths::GetBaseFilename(RigPath)), RF_Public | RF_Standalone | RF_Transactional);
	FAssetRegistryModule::AssetCreated(Rig);
	UIKRigController* Controller = UIKRigController::GetController(Rig);
	Controller->SetSkeletalMesh(Mesh);
	const int32 Solver = Controller->AddSolver(FIKRigFullBodyIKSolver::StaticStruct());
	Controller->SetStartBone(Ref.GetBoneName(Legs.Pelvis), Solver);
	if (FIKRigSolverBase* Base = Controller->GetSolverAtIndex(Solver))
	{
		FIKRigFBIKSettings& Settings = static_cast<FIKRigFullBodyIKSolver*>(Base)->Settings;
		Settings.Iterations = Iterations;
		Settings.RootBehavior = EPBIKRootBehavior::PinToInput;
	}
	TArray<FName> Goals;
	TArray<int32> BallOf;
	BallOf.Init(INDEX_NONE, NP);
	for (int32 P = 0; P < NP; ++P)
	{
		const bool bAnkle = In.Body.Limbs[In.PointLimb[P]].Ankle == In.Points[P];
		Goals.Add(bAnkle ? Controller->AddNewGoal(FName(*(In.Points[P].ToString() + TEXT("_Lock"))), In.Points[P]) : NAME_None);
		if (!bAnkle) continue;
		Controller->ConnectGoalToSolver(Goals.Last(), Solver);
		++Out.Goals;
		for (int32 Q = 0; Q < NP; ++Q)
		{
			if (Q != P && In.PointLimb[Q] == In.PointLimb[P]) BallOf[P] = Q;
		}
	}
	Rig->MarkPackageDirty();
	Out.Rig = Rig;
	FIKRigProcessor Processor;
	Processor.Initialize(Rig, Mesh, FIKRigGoalContainer());
	if (!Processor.IsInitialized())
	{
		Out.Error = FString::Printf(TEXT("The IK Rig on %s did not initialize"), *Mesh->GetName());
		Out.Code = TEXT("IK_FAILED");
		return false;
	}
	const FIKRigSkeleton& IKSkel = Processor.GetSkeleton();
	TArray<int32> IKOf;
	for (int32 B = 0; B < NB; ++B) IKOf.Add(IKSkel.BoneNames.IndexOfByKey(Ref.GetBoneName(B)));
	Out.Output = Plan.Input;
	TArray<FTransform> Pose, Solved;
	Pose.SetNum(IKSkel.BoneNames.Num());
	for (int32 K = 0; K < NK; ++K)
	{
		for (int32 I = 0; I < Pose.Num(); ++I) Pose[I] = IKSkel.RefPoseGlobal.IsValidIndex(I) ? IKSkel.RefPoseGlobal[I] : FTransform::Identity;
		for (int32 B = 0; B < NB; ++B) if (IKOf[B] != INDEX_NONE) Pose[IKOf[B]] = Plan.Input[K][B];
		Processor.SetInputPoseGlobal(Pose);
		const FTransform& Frame = In.Frames.Key[K];
		for (int32 P = 0; P < NP; ++P)
		{
			if (Goals[P].IsNone()) continue;
			const FVector3d Goal = Frame.InverseTransformPosition(Plan.Target[P][K]);
			FQuat Rotation = In.Pose[K][In.PointBone[P]].GetRotation();
			if (const int32 Q = BallOf[P]; Q != INDEX_NONE)
			{
				const FVector3d From = In.Pose[K][In.PointBone[Q]].GetLocation() - In.Pose[K][In.PointBone[P]].GetLocation();
				const FVector3d To = Frame.InverseTransformPosition(Plan.Target[Q][K]) - Goal;
				if (!From.IsNearlyZero() && !To.IsNearlyZero()) Rotation = FQuat::FindBetweenVectors(From, To) * Rotation;
			}
			Processor.SetIKGoal(FIKRigGoal(Goals[P], In.Points[P], Goal, Rotation, 1.0f, 1.0f, EIKRigGoalSpace::Component, EIKRigGoalSpace::Component, true));
		}
		Processor.Solve(FTransform::Identity);
		Processor.GetOutputPoseGlobal(Solved);
		for (int32 B = 0; B < NB; ++B) if (IKOf[B] != INDEX_NONE) Out.Output[K][B] = Solved[IKOf[B]];
		// The root stays the source's: its motion is the clip's.
		Out.Output[K][0] = In.Pose[K][0];
		for (int32 P = 0; P < NP; ++P)
		{
			const double Miss = FVector3d::Dist(Out.Output[K][In.PointBone[P]].GetLocation(), Frame.InverseTransformPosition(Plan.Target[P][K]));
			if (Plan.Weight[P][K] >= 1.0 && Miss > Out.Residual)
			{
				Out.Residual = Miss;
				Out.Point = P;
				Out.Key = K;
			}
		}
	}
	return true;
}
} // namespace McpLocomotion
#endif
