// Copyright (c) 2025 EngineWire Contributors
//
// compile_foot_lock's solve: the engine's own Full Body IK, in the EngineWireFullBodyIK module (the only one linking the
// IK Rig). An IK Rig on the mesh carries the FBIK solver from the pelvis and one goal per foot, on its ankle, with
// position and rotation: the ball is the foot's child, so the foot's transform puts it, and a second goal on it would
// only fight the first. The ankle holds the animation's foot orientation, turned by the least rotation that takes its
// ankle-to-ball onto the targets'. The pelvis is pinned to its input (dropped for reach, banked): the solver bends the
// legs and keeps it. The Character pack plans the targets (McpFootPlan.h) and hands them here in component space. The
// rig is made in the transient package; the pack moves it to its path with the clip, once that is known good.

#include "McpFootLockSolve.h"

#if MCP_HAS_FBIK
#include "Engine/SkeletalMesh.h"
#include "Misc/Paths.h"
#include "Rig/IKRigDefinition.h"
#include "Rig/IKRigProcessor.h"
#include "Rig/Solvers/IKRigFullBodyIK.h"
#include "RigEditor/IKRigController.h"
#include "UObject/Package.h"

namespace McpFullBodyIK
{
UClass* FootLockRigClass()
{
	return UIKRigDefinition::StaticClass();
}

bool SolveFootLock(const McpRig::FFootLockRequest& In, McpRig::FFootLockResult& Out)
{
	if (!In.Mesh || !In.Input || !In.Source || In.Input->Num() != In.Source->Num())
	{
		Out.Error = TEXT("The foot lock's solve was handed no mesh, or no poses for every key");
		Out.Code = TEXT("IK_FAILED");
		return false;
	}
	USkeletalMesh* Mesh = In.Mesh;
	const TArray<TArray<FTransform>>& Input = *In.Input;
	const TArray<TArray<FTransform>>& Source = *In.Source;
	const FReferenceSkeleton& Ref = Mesh->GetRefSkeleton();
	const int32 NB = Ref.GetNum(), NP = In.Points.Num(), NK = Source.Num();
	// The rig is made in the transient package under its output's name: the caller moves it to RigPath once the clip it
	// solves is known good, so a compile refused after the solve leaves the rig an earlier one wrote where it was.
	UPackage* Staging = GetTransientPackage();
	UIKRigDefinition* Rig = NewObject<UIKRigDefinition>(Staging, MakeUniqueObjectName(Staging, UIKRigDefinition::StaticClass(), FName(*FPaths::GetBaseFilename(In.RigPath))),
		RF_Public | RF_Standalone | RF_Transactional);
	UIKRigController* Controller = UIKRigController::GetController(Rig);
	Controller->SetSkeletalMesh(Mesh);
	const int32 Solver = Controller->AddSolver(FIKRigFullBodyIKSolver::StaticStruct());
	Controller->SetStartBone(Ref.GetBoneName(In.Pelvis), Solver);
	if (FIKRigSolverBase* Base = Controller->GetSolverAtIndex(Solver))
	{
		FIKRigFBIKSettings& Settings = static_cast<FIKRigFullBodyIKSolver*>(Base)->Settings;
		Settings.Iterations = In.Iterations;
		Settings.RootBehavior = EPBIKRootBehavior::PinToInput;
	}
	TArray<FName> Goals;
	for (int32 P = 0; P < NP; ++P)
	{
		Goals.Add(In.bGoal[P] ? Controller->AddNewGoal(FName(*(In.Points[P].ToString() + TEXT("_Lock"))), In.Points[P]) : NAME_None);
		if (!In.bGoal[P]) continue;
		Controller->ConnectGoalToSolver(Goals.Last(), Solver);
		++Out.Goals;
	}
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
	Out.Output = Input;
	TArray<FTransform> Pose, Solved;
	Pose.SetNum(IKSkel.BoneNames.Num());
	for (int32 K = 0; K < NK; ++K)
	{
		for (int32 I = 0; I < Pose.Num(); ++I) Pose[I] = IKSkel.RefPoseGlobal.IsValidIndex(I) ? IKSkel.RefPoseGlobal[I] : FTransform::Identity;
		for (int32 B = 0; B < NB; ++B) if (IKOf[B] != INDEX_NONE) Pose[IKOf[B]] = Input[K][B];
		Processor.SetInputPoseGlobal(Pose);
		for (int32 P = 0; P < NP; ++P)
		{
			if (Goals[P].IsNone()) continue;
			const FVector3d Goal = In.Target[P][K];
			FQuat Rotation = Source[K][In.PointBone[P]].GetRotation();
			if (const int32 Q = In.BallOf[P]; Q != INDEX_NONE)
			{
				const FVector3d From = Source[K][In.PointBone[Q]].GetLocation() - Source[K][In.PointBone[P]].GetLocation();
				const FVector3d To = In.Target[Q][K] - Goal;
				if (!From.IsNearlyZero() && !To.IsNearlyZero()) Rotation = FQuat::FindBetweenVectors(From, To) * Rotation;
			}
			Processor.SetIKGoal(FIKRigGoal(Goals[P], In.Points[P], Goal, Rotation, 1.0f, 1.0f, EIKRigGoalSpace::Component, EIKRigGoalSpace::Component, true));
		}
		Processor.Solve(FTransform::Identity);
		Processor.GetOutputPoseGlobal(Solved);
		for (int32 B = 0; B < NB; ++B) if (IKOf[B] != INDEX_NONE) Out.Output[K][B] = Solved[IKOf[B]];
		// The root stays the source's: its motion is the clip's.
		Out.Output[K][0] = Source[K][0];
		for (int32 P = 0; P < NP; ++P)
		{
			const double Miss = FVector3d::Dist(Out.Output[K][In.PointBone[P]].GetLocation(), In.Target[P][K]);
			if (In.Weight[P][K] >= 1.0 && Miss > Out.Residual)
			{
				Out.Residual = Miss;
				Out.Point = P;
				Out.Key = K;
			}
		}
	}
	return true;
}
} // namespace McpFullBodyIK
#endif
