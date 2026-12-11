// Copyright (c) 2025 EngineWire Contributors
//
// prove_ragdoll's get-up check. How the settled body lies is read from the pelvis. A lie the get-up table meets with a
// roll first (a biped on its side, a four-legged body on its back) is a trap only if the roll fails: the whole body is
// set rolling over its leading edge toward the lie the table wants and simulated on; a limb or a fold that holds it
// keeps it.

#include "Ragdoll/McpRagdollProof.h"

#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "PhysicsEngine/BodyInstance.h"

namespace McpRagdoll
{
namespace
{
// A shape this close to the floor (cm) touches it; the roll gets this many times the energy that tipping the body over
// its leading edge takes as one rigid body.
constexpr double FloorContact = 2.0;
constexpr double RollEnergy = 2.0;
} // namespace

bool ReadLie(const FProofInput& In, const FTrunk& Trunk, const FSimBody& Sim, FString& OutLies, FVector3d& OutRollAxis)
{
	FBodyInstance* PB = Sim.At(Trunk.Pelvis);
	if (!PB) return false;
	const FQuat R = PB->GetUnrealWorldTransform().GetRotation();
	const FVector3d BellyW = R.RotateVector(Trunk.BellyInPelvis), LateralW = R.RotateVector(Trunk.LateralInPelvis);
	const double Down = BellyW | -FVector3d::ZAxisVector;
	const double Side = LateralW | -FVector3d::ZAxisVector;
	if (In.Anatomy.bQuadruped)
	{
		OutLies = Down > 0.5 ? TEXT("sternal") : (Down < -0.5 ? TEXT("dorsal") : (Side > 0.0 ? TEXT("lateral_left") : TEXT("lateral_right")));
		// From the back onto the side it leans to: the belly turns toward that side.
		OutRollAxis = (BellyW ^ (Side >= 0.0 ? LateralW : -LateralW)).GetSafeNormal();
		return Down < -0.5;
	}
	OutLies = Down > 0.5 ? TEXT("face_down") : (Down < -0.5 ? TEXT("face_up") : (Side > 0.0 ? TEXT("left_side") : TEXT("right_side")));
	// From the side onto the front: the belly turns toward the floor.
	OutRollAxis = (BellyW ^ -FVector3d::ZAxisVector).GetSafeNormal();
	return FMath::Abs(Down) <= 0.5;
}

bool RollOut(const FProofInput& In, const TArray<FAssetBody>& Bodies, const FTrunk& Trunk, const FSimBody& Sim, const FVector3d& RollAxis, FRoll& Out)
{
	const int32 NB = Bodies.Num();
	FVector3d Com = FVector3d::ZeroVector;
	double M = 0.0;
	for (int32 K = 0; K < NB; ++K)
	{
		if (FBodyInstance* BI = Sim.At(K))
		{
			Com += BI->GetBodyMass() * BI->GetCOMPosition();
			M += BI->GetBodyMass();
		}
	}
	Com /= FMath::Max(M, 1e-9);
	// The roll pivots on the body's leading edge on the floor: the furthest point of any shape touching the
	// floor along the way the centre of mass tips (an arm lying in front is the edge to roll over). Its speed
	// gives the body RollEnergy times what tipping it over that edge takes as one rigid body,
	// 1/2 I_P w^2 = M g (|c - P| - c_z), I_P about the edge; the rest of the energy goes to the limbs' own swing.
	const FVector3d Tip = (RollAxis ^ FVector3d::ZAxisVector).GetSafeNormal();
	FVector3d Pivot(Com.X, Com.Y, 0.0);
	double Lead = -1e300;
	for (int32 K = 0; K < NB; ++K)
	{
		FBodyInstance* BI = Sim.At(K);
		if (!BI || Bodies[K].BoneIndex == INDEX_NONE) continue;
		const FTransform ToWorld = In.Skeleton.Bones[Bodies[K].BoneIndex].Component.Inverse() * BI->GetUnrealWorldTransform();
		for (const FShape& Sh : Bodies[K].Shapes)
		{
			for (const FVector3d& End : {Sh.A, Sh.B})
			{
				const FVector3d W = ToWorld.TransformPosition(End);
				if (W.Z - Sh.Radius > FloorContact) continue;
				const double Along = (W | Tip) + Sh.Radius;
				if (Along > Lead)
				{
					Lead = Along;
					Pivot = FVector3d(W.X, W.Y, 0.0) + Sh.Radius * Tip;
				}
			}
		}
	}
	double I = 0.0;
	for (int32 K = 0; K < NB; ++K)
	{
		if (FBodyInstance* BI = Sim.At(K))
		{
			const FVector3d D = BI->GetCOMPosition() - Pivot;
			const FVector3d Local = BI->GetMassSpaceToWorldSpace().GetRotation().UnrotateVector(RollAxis);
			const FVector3d Principal = BI->GetBodyInertiaTensor();
			I += BI->GetBodyMass() * (D - (D | RollAxis) * RollAxis).SizeSquared() + Principal.X * Local.X * Local.X + Principal.Y * Local.Y * Local.Y + Principal.Z * Local.Z * Local.Z;
		}
	}
	const FVector3d Arm = Com - Pivot;
	const double Barrier = FMath::Max(0.0, (Arm - (Arm | RollAxis) * RollAxis).Size() - Com.Z);
	Out.Speed = FMath::Sqrt(2.0 * RollEnergy * M * StandardGravity * Barrier / FMath::Max(I, 1e-9));
	const FVector3d Omega = RollAxis * Out.Speed;
	Sim.Comp->WakeAllRigidBodies(); // a settled body sleeps, and a sleeping body keeps no velocity set on it
	for (int32 K = 0; K < NB; ++K)
	{
		if (FBodyInstance* BI = Sim.At(K))
		{
			BI->SetAngularVelocityInRadians(BI->GetUnrealWorldAngularVelocityInRadians() + Omega, false);
			BI->SetLinearVelocity(BI->GetUnrealWorldVelocity() + (Omega ^ (BI->GetCOMPosition() - Pivot)), false);
		}
	}
	const int32 RollSteps = FMath::Max(1, FMath::RoundToInt(In.RollSeconds / In.Dt));
	const FQuat Before = Sim.At(Trunk.Pelvis)->GetUnrealWorldTransform().GetRotation();
	// The get-up takes over at the first frame the body lies the way the table gets up from, so the roll
	// succeeds if any frame of it gets there.
	bool bReached = false;
	FVector3d Unused;
	for (int32 Step = 0; Step < RollSteps && !bReached; ++Step)
	{
		Sim.World->Tick(LEVELTICK_All, In.Dt);
		++GFrameCounter;
		Out.Turned = FMath::Max(Out.Turned, FMath::RadiansToDegrees(Before.AngularDistance(Sim.At(Trunk.Pelvis)->GetUnrealWorldTransform().GetRotation())));
		bReached = !ReadLie(In, Trunk, Sim, Out.RolledTo, Unused);
	}
	return bReached;
}
} // namespace McpRagdoll
