// Copyright (c) 2025 EngineWire Contributors
//
// The load a body's drive carries. Chaos's acceleration-mode drive multiplies its strengths by the constraint's own
// inertia, which for a body driven toward a kinematic target is the body's own inertia about its centre of mass; but
// the body has to swing everything below it in the tree. Treating that subtree as rigid with the parent held, it turns
// about the joint with its composite rigid-body inertia (Featherstone's composite-rigid-body algorithm, summed leaf to
// root with the parallel-axis term), so a drive written at w^2 gives the subtree only w^2 / load, load = composite
// inertia over the body's own. compile_ragdoll multiplies each body's strengths by its load so every subtree swings at
// the profile's frequency; compile_physics_animation divides by it to judge the mode a drive actually gives. Inertia is
// taken as the mean over axes (a third of the tensor's trace, about the joint: tr(I) / 3 + 2/3 m d^2), since a drive
// turns its body about whatever axis the error is on.

#include "Ragdoll/McpRagdoll.h"

namespace McpRagdoll
{
TArray<double> SubtreeLoad(const TArray<FMassPoint>& Bodies)
{
	const int32 N = Bodies.Num();
	TArray<TArray<int32>> Below;
	Below.SetNum(N);
	for (int32 K = 0; K < N; ++K)
	{
		// Each body lists itself and every body under it (parents come first or not: walk up from each).
		for (int32 At = K, Guard = 0; At != INDEX_NONE && Guard <= N; At = Bodies[At].Parent, ++Guard) Below[At].Add(K);
	}
	TArray<double> Load;
	Load.Init(1.0, N);
	for (int32 K = 0; K < N; ++K)
	{
		if (Bodies[K].Parent == INDEX_NONE || Bodies[K].MeanInertia <= 0.0) continue;
		double Composite = 0.0;
		for (const int32 J : Below[K]) Composite += Bodies[J].MeanInertia + 2.0 / 3.0 * Bodies[J].Mass * FVector3d::DistSquared(Bodies[J].Com, Bodies[K].Joint);
		Load[K] = FMath::Max(1.0, Composite / Bodies[K].MeanInertia);
	}
	return Load;
}

double CapsuleMeanInertia(const FBody& B)
{
	// A solid capsule of B's mass: the cylinder and the two caps (as a sphere split about the cylinder's ends).
	const double R = B.Radius, L = B.Length;
	const double Vc = PI * R * R * L, Vs = 4.0 / 3.0 * PI * R * R * R;
	const double Mc = B.Mass * Vc / FMath::Max(Vc + Vs, 1e-9), Ms = B.Mass - Mc;
	const double Axial = 0.5 * Mc * R * R + 0.4 * Ms * R * R;
	const double Across = Mc * (L * L / 12.0 + R * R / 4.0) + Ms * (0.4 * R * R + L * L / 4.0 + 3.0 * L * R / 8.0);
	return (Axial + 2.0 * Across) / 3.0;
}

void PlanDriveLoads(const McpAutoRig::FSkeleton& Skeleton, FCompiled& Compiled)
{
	TArray<FMassPoint> Points;
	for (const FBody& B : Compiled.Bodies)
	{
		FMassPoint P;
		P.Parent = B.ParentBody;
		P.Mass = B.Mass;
		P.Com = B.Center;
		P.MeanInertia = CapsuleMeanInertia(B);
		P.Joint = Skeleton.Bones[B.Bone].Component.GetLocation();
		Points.Add(P);
	}
	Compiled.DriveLoad = SubtreeLoad(Points);
}
} // namespace McpRagdoll
