// Copyright (c) 2025 EngineWire Contributors
//
// compile_foot_lock's solve, handed to the engine's own Full Body IK: the plan's input pose, the clip's own pose and
// every point's target carried into component space key by key, a goal on each ankle with the ball of its limb to turn
// it by. The IK Rig itself is made and run by the EngineWireFullBodyIK module (McpFootLockSolve), loaded only where the
// IK Rig loads; the handler moves it to its path with the clip.

#include "Locomotion/McpFootPlan.h"

#include "McpRigSolvers.h"

namespace McpLocomotion
{
bool SolveFootLock(USkeletalMesh* Mesh, const FFootInput& In, const FLegs& Legs, const FFootPlan& Plan, int32 Iterations, const FString& RigPath, FSolved& Out)
{
	McpRig::IFullBodyIKSolver* Solver = McpRig::FindSolver<McpRig::IFullBodyIKSolver>();
	if (!Solver)
	{
		Out.Error = TEXT("The IK Rig's Full Body IK is not loaded (EngineWireFullBodyIK loads where the IK Rig plugin is on, UE 5.6 and later)");
		Out.Code = TEXT("FBIK_NOT_BUILT");
		return false;
	}
	const int32 NP = In.Points.Num(), NK = In.Pose.Num();
	McpRig::FFootLockRequest Request;
	Request.Mesh = Mesh;
	Request.RigPath = RigPath;
	Request.Iterations = Iterations;
	Request.Pelvis = Legs.Pelvis;
	Request.Points = In.Points;
	Request.PointBone = In.PointBone;
	Request.BallOf.Init(INDEX_NONE, NP);
	for (int32 P = 0; P < NP; ++P)
	{
		const bool bAnkle = In.Body.Limbs[In.PointLimb[P]].Ankle == In.Points[P];
		Request.bGoal.Add(bAnkle);
		if (!bAnkle) continue;
		for (int32 Q = 0; Q < NP; ++Q)
		{
			if (Q != P && In.PointLimb[Q] == In.PointLimb[P]) Request.BallOf[P] = Q;
		}
	}
	// The poses are read where they lie: a copy of each would be a full clip held twice more.
	Request.Input = &Plan.Input;
	Request.Source = &In.Pose;
	Request.Weight = Plan.Weight;
	Request.Target.SetNum(NP);
	for (int32 P = 0; P < NP; ++P)
	{
		Request.Target[P].SetNum(NK);
		for (int32 K = 0; K < NK; ++K) Request.Target[P][K] = In.Frames.Key[K].InverseTransformPosition(Plan.Target[P][K]);
	}
	McpRig::FFootLockResult Solved;
	const bool bOk = Solver->SolveFootLock(Request, Solved);
	Out.Rig = Solved.Rig;
	Out.Output = MoveTemp(Solved.Output);
	Out.Goals = Solved.Goals;
	Out.Residual = Solved.Residual;
	Out.Point = Solved.Point;
	Out.Key = Solved.Key;
	Out.Error = Solved.Error;
	Out.Code = Solved.Code;
	return bOk;
}
} // namespace McpLocomotion
