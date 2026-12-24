// Copyright (c) 2025 EngineWire Contributors
//
// The body over compile_foot_lock's feet. On a turn the trunk banks into it by atan(v w / g) (v the speed, w the path's
// turn rate), rolled about the facing axis around the floor under the pelvis. The pelvis drops as far as the farthest
// goal needs: below its animated point, or out of the leg's reach (its hip-to-ankle length in the reference pose, a
// little bent) from the hip where the bank puts it. Both run through the critically damped follower forward and back
// (zero phase: the clip is known ahead), the drop kept at least what each key needs.

#include "Locomotion/McpFootPlan.h"

namespace McpLocomotion
{
namespace
{
constexpr double StandardGravity = 980.0; // cm/s^2
constexpr double PelvisHz = 4.0;
constexpr double BankHz = 2.0;
} // namespace

void PlanBody(const FFootInput& In, const FLegs& Legs, FFootPlan& Plan)
{
	const int32 NP = In.Points.Num(), NK = In.Pose.Num(), NB = In.Pose[0].Num();
	const double Dt = In.Dt;
	TArray<double> Want;
	double Turn = 0.0;
	for (int32 K = 0; K < NK; ++K)
	{
		double V = In.Carry.Velocity.Size(), W = In.Carry.TurnRate;
		if (In.bRootMotion)
		{
			const int32 A = FMath::Max(K - 1, 0), B = FMath::Min(K + 1, NK - 1), C = FMath::Min(K + 2, NK - 1);
			const FVector3d V0 = (In.Pose[B][0].GetLocation() - In.Pose[A][0].GetLocation()) / FMath::Max((B - A) * Dt, 1e-6);
			const FVector3d V1 = (In.Pose[C][0].GetLocation() - In.Pose[K][0].GetLocation()) / FMath::Max((C - K) * Dt, 1e-6);
			V = FVector2D(V0.X, V0.Y).Size();
			// A turn needs a direction before and after: nothing comes after the last key, and a root that stands has none.
			// Each direction is the one half way between its two keys: a key apart, but half a key at either end.
			const int32 Halves = K + C - A - B;
			if (C > K && Halves > 0 && V0.SizeSquared2D() > 1.0 && V1.SizeSquared2D() > 1.0)
			{
				Turn = FMath::UnwindRadians(FMath::Atan2(V1.Y, V1.X) - FMath::Atan2(V0.Y, V0.X)) / (0.5 * Halves * Dt);
			}
			W = Turn;
		}
		Want.Add(In.bBank ? BankAngleDeg(V, W, StandardGravity, In.MaxBankDeg) : 0.0);
	}
	Plan.Bank = ZeroPhase(Want, BankHz, Dt, In.bLoop);
	// Into the turn: up toward the turn's side (a right turn, w > 0, leans right).
	const FVector3d Right(-In.Body.Forward.Y, In.Body.Forward.X, 0.0);
	const FVector3d Axis = FVector3d::CrossProduct(FVector3d::ZAxisVector, Right).GetSafeNormal();
	auto RollAt = [&](int32 K) { return FQuat(Axis, FMath::DegreesToRadians(Plan.Bank[K])); };
	auto PivotAt = [&](int32 K)
	{
		const FVector3d PelvisAt = In.Pose[K][Legs.Pelvis].GetLocation();
		double FloorZ = PelvisAt.Z;
		for (int32 P = 0; P < NP; ++P) FloorZ = FMath::Min(FloorZ, In.Pose[K][In.PointBone[P]].GetLocation().Z - In.Rest[P]);
		return FVector3d(PelvisAt.X, PelvisAt.Y, FloorZ);
	};
	TArray<double> Need;
	for (int32 K = 0; K < NK; ++K)
	{
		const FQuat Roll = RollAt(K);
		const FVector3d Pivot = PivotAt(K);
		// The lowest goal's rise over its animated point (negative: below it), so a body whose every foot stands higher
		// (stairs climbed with root motion) rises with them, then lowered for every leg's reach.
		double Drop = NP > 0 ? TNumericLimits<double>::Max() : 0.0;
		for (int32 P = 0; P < NP; ++P)
		{
			const FVector3d G = In.Frames.Key[K].InverseTransformPosition(Plan.Target[P][K]);
			Drop = FMath::Min(Drop, G.Z - In.Pose[K][In.PointBone[P]].GetLocation().Z);
			if (Legs.HipOf[P] == INDEX_NONE) continue;
			const FVector3d Hip = Roll.RotateVector(In.Pose[K][Legs.HipOf[P]].GetLocation() - Pivot) + Pivot;
			const double Across = FVector2D(Hip.X - G.X, Hip.Y - G.Y).Size();
			const double Leg = 0.995 * Legs.LegLength[P];
			const double Over = (Hip.Z - G.Z) - FMath::Sqrt(FMath::Max(Leg * Leg - Across * Across, 0.0));
			if (Over > 0.0) Drop = FMath::Min(Drop, -Over);
		}
		Need.Add(Drop);
	}
	Plan.Drop = LowerEnvelope(Need, PelvisHz, Dt, In.bLoop);
	// The solve's input: the trunk rolled and dropped; the solver keeps the pelvis there and bends the legs to the goals.
	Plan.Input = In.Pose;
	for (int32 K = 0; K < NK; ++K)
	{
		const FQuat Roll = RollAt(K);
		const FVector3d Pivot = PivotAt(K);
		for (int32 B = 1; B < NB; ++B)
		{
			FTransform T = In.Pose[K][B];
			T.SetLocation(Roll.RotateVector(T.GetLocation() - Pivot) + Pivot + FVector3d(0.0, 0.0, Plan.Drop[K]));
			T.SetRotation(Roll * T.GetRotation());
			Plan.Input[K][B] = T;
		}
	}
}
} // namespace McpLocomotion
