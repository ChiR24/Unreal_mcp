// Copyright (c) 2025 EngineWire Contributors
//
// The path compile_foot_lock drives every contact point along. A key within a key step of a plant is held in full, so the
// keys around it interpolate nothing; the hold eases in over lockBlend before the foot lands and out over releaseBlend
// after it lifts, along the ground only (the foot comes down and lifts off as the animation does). A foot placed off where
// it landed moves there over the swing before it. Off its hold a foot clears the ground under it, and its points keep the
// foot's shape. The holds are then stretched over the plants the targets themselves make, as the oracle will read them
// on the ground asked for, so nothing it reads as planted is left free (and again over the written clip's own plants).

#include "Locomotion/McpFootPlan.h"

namespace McpLocomotion
{
namespace
{
constexpr double SwingHz = 8.0;

void MakeTargets(const FFootInput& In, FFootPlan& Plan)
{
	const int32 NP = In.Points.Num(), NK = In.Pose.Num();
	const double Dt = In.Dt;
	TArray<TArray<FVector3d>> Held = Plan.World;
	TArray<TArray<FVector2D>> ShiftAt;
	TArray<TArray<FQuat>> PitchAt;
	Plan.Weight.SetNum(NP);
	ShiftAt.SetNum(NP);
	PitchAt.SetNum(NP);
	for (int32 P = 0; P < NP; ++P)
	{
		Plan.Weight[P].Init(0.0, NK);
		ShiftAt[P].Init(FVector2D::ZeroVector, NK);
		PitchAt[P].Init(FQuat::Identity, NK);
	}
	for (const FHold& H : Plan.Holds)
	{
		const int32 P = H.Point;
		// A looping clip's keys are also seen a cycle before and after, for plants across its wrap.
		for (int32 C = In.bLoop ? -1 : 0; C <= (In.bLoop ? 1 : 0); ++C)
		{
			for (int32 K = 0; K < NK; ++K)
			{
				const double Tau = K * Dt + C * In.Length;
				const double W = Tau < H.T0 - Dt ? ReleaseWeight(H.T0 - Dt - Tau, In.BlendIn) : (Tau > H.T1 + Dt ? ReleaseWeight(Tau - H.T1 - Dt, In.BlendOut) : 1.0);
				if (W <= 0.0 || W <= Plan.Weight[P][K]) continue;
				// The held point seen from this key (a key of another cycle sees it that many cycles off).
				const FTransform Seeing = In.Frames.At(K, C).Inverse() * In.Frames.Key[K];
				Held[P][K] = Seeing.TransformPosition(H.At);
				const FVector3d S = Seeing.TransformVector(FVector3d(H.Shift.X, H.Shift.Y, 0.0));
				ShiftAt[P][K] = FVector2D(S.X, S.Y);
				const FQuat Turn = Seeing.GetRotation();
				PitchAt[P][K] = Turn * Plan.Holds[H.Stance].Pitch * Turn.Inverse();
				Plan.Weight[P][K] = W;
			}
		}
	}
	Plan.Target = Plan.World;
	for (int32 Limb = 0; Limb < In.Body.Limbs.Num(); ++Limb)
	{
		// The placement carried through the swing, eased between the plants that hold the foot.
		TArray<int32> Keys;
		TArray<FVector2D> Shift;
		Shift.Init(FVector2D::ZeroVector, NK);
		for (int32 K = 0; K < NK; ++K)
		{
			double Best = 0.0;
			for (int32 P = 0; P < NP; ++P)
			{
				if (In.PointLimb[P] == Limb && Plan.Weight[P][K] > Best) { Best = Plan.Weight[P][K]; Shift[K] = ShiftAt[P][K]; }
			}
			if (Best > 0.0) Keys.Add(K);
		}
		for (int32 I = 0; I < Keys.Num(); ++I)
		{
			const int32 A = Keys[I];
			const int32 B = I + 1 < Keys.Num() ? Keys[I + 1] : (In.bLoop ? Keys[0] + NK - 1 : INDEX_NONE);
			// The keys of a loop are a cycle: its last key is its first.
			for (int32 K = A + 1; B != INDEX_NONE && K < B; ++K)
			{
				Shift[K % (NK - 1)] = FMath::Lerp(Shift[A], Shift[B % (NK - 1)], FMath::SmoothStep(0.0, 1.0, double(K - A) / (B - A)));
			}
		}
		if (!Keys.IsEmpty() && !In.bLoop)
		{
			for (int32 K = 0; K < Keys[0]; ++K) Shift[K] = Shift[Keys[0]];
			for (int32 K = Keys.Last() + 1; K < NK; ++K) Shift[K] = Shift[Keys.Last()];
		}
		if (In.bLoop) Shift[NK - 1] = Shift[0];
		for (int32 P = 0; P < NP; ++P)
		{
			if (In.PointLimb[P] != Limb) continue;
			for (int32 K = 0; K < NK; ++K)
			{
				const double W = Plan.Weight[P][K];
				Plan.Target[P][K] = FMath::Lerp(Plan.World[P][K] + FVector3d(Shift[K].X, Shift[K].Y, 0.0), Held[P][K], W);
				if (W < 1.0) Plan.Target[P][K].Z = Plan.World[P][K].Z;
			}
		}
		// Off its hold the foot clears the ground under it: lifted by the highest ground under either of its points over
		// the floor under the component, through the follower forward and back and never below what any key needs (an
		// upper envelope: the foot rises before a step's edge, not into it), the whole foot by one lift.
		TArray<double> Below; // minus the highest ground under the foot, over the floor
		Below.Init(TNumericLimits<double>::Max(), NK);
		const double Ground0 = In.Ground.HeightAt(FVector2D::ZeroVector);
		for (int32 P = 0; P < NP; ++P)
		{
			if (In.PointLimb[P] != Limb) continue;
			for (int32 K = 0; K < NK; ++K)
			{
				const FVector3d O = In.Frames.Key[K].GetLocation();
				// The ground under the capsule (in place) or the clip's start (root motion) is the component's floor.
				const double Floor = In.bRootMotion ? Ground0 : In.Ground.HeightAt(FVector2D(O.X, O.Y));
				Below[K] = FMath::Min(Below[K], Floor - In.Ground.HeightAt(FVector2D(Plan.Target[P][K].X, Plan.Target[P][K].Y)));
			}
		}
		const TArray<double> Lift = LowerEnvelope(Below, SwingHz, Dt, In.bLoop);
		for (int32 P = 0; P < NP; ++P)
		{
			if (In.PointLimb[P] != Limb) continue;
			for (int32 K = 0; K < NK; ++K)
			{
				if (Plan.Weight[P][K] < 1.0) Plan.Target[P][K].Z -= Lift[K];
			}
		}
	}
	// The foot is rigid: while one point of a foot is held harder than the other, the other rides it at the offset the
	// animation gives the two, turned as the foot stands on its ground (a heel lifting off a held ball turns about the
	// ball as the animation turns it, rather than easing toward where the animation's ball slid to); held as hard, each
	// keeps its own hold (the second set by the first when it landed, so the two agree).
	TArray<TArray<FVector3d>> Moved = Plan.Target;
	for (int32 P = 0; P < NP; ++P)
	{
		for (int32 Q = 0; Q < NP; ++Q)
		{
			if (Q == P || In.PointLimb[Q] != In.PointLimb[P]) continue;
			for (int32 K = 0; K < NK; ++K)
			{
				if (Plan.Weight[Q][K] > Plan.Weight[P][K]) Moved[P][K] = Plan.Target[Q][K] + PitchAt[Q][K].RotateVector(Plan.World[P][K] - Plan.World[Q][K]);
			}
		}
	}
	Plan.Target = MoveTemp(Moved);
}

// What the targets plant, read as the oracle reads the written clip: height over the ground under each point above its
// own lowest, and its vertical speed, through the oracle's trigger.
TArray<TArray<bool>> TargetContacts(const FFootInput& In, const FFootPlan& Plan)
{
	TArray<TArray<bool>> Out;
	for (const TArray<FVector3d>& X : Plan.Target)
	{
		TArray<double> H;
		double Low = TNumericLimits<double>::Max();
		for (const FVector3d& Each : X)
		{
			H.Add(Each.Z - In.Ground.HeightAt(FVector2D(Each.X, Each.Y)));
			Low = FMath::Min(Low, H.Last());
		}
		for (double& Each : H) Each -= Low;
		Out.Add(Contacts(H, VerticalSpeed(X, In.Dt), TArray<double>(), In.Trigger, In.Dt, In.bLoop));
	}
	return Out;
}
} // namespace

void PlanTargets(const FFootInput& In, FFootPlan& Plan)
{
	const int32 NP = In.Points.Num(), NK = In.Pose.Num();
	Plan.World.SetNum(NP);
	for (int32 P = 0; P < NP; ++P)
	{
		Plan.World[P].Reset();
		for (int32 K = 0; K < NK; ++K) Plan.World[P].Add(In.Frames.Key[K].TransformPosition(In.Pose[K][In.PointBone[P]].GetLocation()));
	}
	MakeTargets(In, Plan);
	for (int32 Round = 0; Round < 4 && StretchHolds(In, Plan, TargetContacts(In, Plan), In.Dt); ++Round) MakeTargets(In, Plan);
}

bool StretchHolds(const FFootInput& In, FFootPlan& Plan, const TArray<TArray<bool>>& Contact, double Dt)
{
	bool bChanged = false;
	const double Length = In.Length;
	for (int32 P = 0; P < Contact.Num(); ++P)
	{
		for (const FPlant& Run : Plants(Contact[P], In.bLoop))
		{
			const double R0 = Run.First * Dt, R1 = Run.Last * Dt + (Run.Last < Run.First ? Length : 0.0);
			for (FHold& Hold : Plan.Holds)
			{
				if (Hold.Point != P) continue;
				for (int32 Cycle = In.bLoop ? -1 : 0; Cycle <= (In.bLoop ? 1 : 0); ++Cycle)
				{
					const double A = R0 + Cycle * Length, B = R1 + Cycle * Length;
					if (A > Hold.T1 + In.Dt || B < Hold.T0 - In.Dt) continue;
					const bool bStretch = A < Hold.T0 - 1e-9 || B > Hold.T1 + 1e-9;
					Hold.T0 = FMath::Min(Hold.T0, A);
					Hold.T1 = FMath::Max(Hold.T1, B);
					Plan.Stretched += bStretch ? 1 : 0;
					bChanged |= bStretch;
					break;
				}
			}
		}
	}
	return bChanged;
}
} // namespace McpLocomotion
