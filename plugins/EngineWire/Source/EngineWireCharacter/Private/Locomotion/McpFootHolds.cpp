// Copyright (c) 2025 EngineWire Contributors
//
// Where compile_foot_lock holds each plant. A foot is one rigid body: a point that plants while the other point of its
// foot is already held is held where the foot puts it from that hold, turned in its vertical plane until it stands on its
// own ground (on a slope the foot pitches with it), its length kept. A foot that lands with nothing of it held stands
// where it lands, unless the ground there is no plane under the whole sole (it hangs over a step's edge): it is then
// placed the least distance along the climb that puts the sole, from behind its heel point to past its ball, on one
// plane, up to a tread's run.

#include "Locomotion/McpFootPlan.h"

namespace McpLocomotion
{
FTransform FWorldFrames::At(int32 K, int32 C) const
{
	FTransform T = Key[K];
	for (int32 I = 0; I < C; ++I) T = T * Cycle;
	for (int32 I = 0; I > C; --I) T = T * Cycle.Inverse();
	return T;
}

double TrunkRollDeg(const FVector3d& Pelvis, const FVector3d& Top, const FVector2D& Forward)
{
	const FVector3d D = Top - Pelvis;
	const FVector2D Right(-Forward.Y, Forward.X);
	return FMath::RadiansToDegrees(FMath::Atan2(D.X * Right.X + D.Y * Right.Y, D.Z));
}

namespace
{
// The least move along the climb that puts the sole from From to To on one plane of the ground (zero if it is one).
FVector2D PlaceSole(const FGround& Ground, const FVector2D& From, const FVector2D& To)
{
	auto Plane = [&](const FVector2D& S)
	{
		const double HA = Ground.HeightAt(From + S), HB = Ground.HeightAt(To + S);
		for (int32 I = 1; I < 8; ++I)
		{
			const double U = I / 8.0;
			if (FMath::Abs(Ground.HeightAt(FMath::Lerp(From, To, U) + S) - FMath::Lerp(HA, HB, U)) > 0.25) return false;
		}
		return true;
	};
	if (Ground.IsFlat() || From.Equals(To) || Plane(FVector2D::ZeroVector)) return FVector2D::ZeroVector;
	const double Reach = Ground.Run > 0.0 ? Ground.Run : 30.0;
	for (double D = 0.5; D <= Reach; D += 0.5)
	{
		for (const double Sign : {1.0, -1.0})
		{
			if (Plane(Sign * D * Ground.Along)) return Sign * D * Ground.Along;
		}
	}
	return FVector2D::ZeroVector;
}
} // namespace

TArray<FHold> PlaceHolds(const FFootInput& In)
{
	const int32 NP = In.Points.Num();
	TArray<FHold> Holds;
	for (int32 P = 0; P < NP; ++P)
	{
		for (const FPlant& Plant : Plants(In.Contact[P], In.bLoop))
		{
			FHold H;
			H.Point = P;
			H.First = Plant.First;
			H.T0 = Plant.First * In.FineDt;
			H.T1 = Plant.Last * In.FineDt + (Plant.Last < Plant.First ? In.Length : 0.0);
			H.At = In.Seen[P][Plant.First];
			Holds.Add(H);
		}
	}
	Holds.Sort([](const FHold& A, const FHold& B) { return A.T0 < B.T0; });
	// M holds its foot when L lands: L's landing falls in M's plant (across a loop's wrap too).
	auto Covers = [&](int32 M, int32 L)
	{
		const FHold& A = Holds[M];
		const FHold& B = Holds[L];
		if (M == L || A.Point == B.Point || In.PointLimb[A.Point] != In.PointLimb[B.Point]) return false;
		double D = B.T0 - A.T0;
		if (In.bLoop) D = FMath::Fmod(D + 2.0 * In.Length, In.Length);
		return D >= 0.0 && D <= A.T1 - A.T0 && !(D == 0.0 && M > L);
	};
	TArray<bool> Done;
	Done.Init(false, Holds.Num());
	for (int32 Round = 0; Round <= Holds.Num() && Done.Contains(false); ++Round)
	{
		for (int32 I = 0; I < Holds.Num(); ++I)
		{
			if (Done[I]) continue;
			FHold& L = Holds[I];
			int32 By = INDEX_NONE;
			for (int32 J = 0; J < Holds.Num() && By == INDEX_NONE; ++J) By = Covers(J, I) ? J : INDEX_NONE;
			// A ring of holds each covering the next is broken by the last one left standing on its own.
			if (By != INDEX_NONE && !Done[By] && Round < Holds.Num()) continue;
			if (By != INDEX_NONE && Done[By])
			{
				const FHold& M = Holds[By];
				const FVector3d Offset = In.Seen[L.Point][L.First] - In.Seen[M.Point][L.First];
				const FVector2D Way = FVector2D(Offset.X, Offset.Y).GetSafeNormal();
				const double Size = Offset.Size();
				double Across = FVector2D(Offset.X, Offset.Y).Size();
				for (int32 Fit = 0; Fit < 4; ++Fit)
				{
					const double Up = In.Ground.HeightAt(FVector2D(M.At.X, M.At.Y) + Across * Way) + In.Rest[L.Point] - M.At.Z;
					Across = FMath::Sqrt(FMath::Max(Size * Size - Up * Up, 0.0));
				}
				const FVector2D XY = FVector2D(M.At.X, M.At.Y) + Across * Way;
				L.At = FVector3d(XY.X, XY.Y, In.Ground.HeightAt(XY) + In.Rest[L.Point]);
				L.Shift = M.Shift;
				L.Stance = M.Stance;
				Holds[M.Stance].Pitch = FQuat::FindBetweenVectors(Offset, L.At - M.At);
			}
			else
			{
				// The sole: from a quarter of the foot behind this point to a quarter past the other.
				FVector2D Sole = FVector2D::ZeroVector;
				for (int32 Q = 0; Q < NP; ++Q)
				{
					if (Q == L.Point || In.PointLimb[Q] != In.PointLimb[L.Point]) continue;
					const FVector3d O = In.Seen[Q][L.First] - In.Seen[L.Point][L.First];
					Sole = FVector2D(O.X, O.Y);
				}
				const FVector2D Here(L.At.X, L.At.Y);
				L.Shift = PlaceSole(In.Ground, Here - 0.25 * Sole, Here + 1.25 * Sole);
				L.Stance = I;
				L.At += FVector3d(L.Shift.X, L.Shift.Y, 0.0);
				L.At.Z = In.Ground.HeightAt(FVector2D(L.At.X, L.At.Y)) + In.Rest[L.Point];
			}
			Done[I] = true;
		}
	}
	return Holds;
}

FLegs FindLegs(const FReferenceSkeleton& Ref, const FFootInput& In)
{
	FLegs Legs;
	const int32 NB = Ref.GetNum();
	// The pelvis: the lowest common ancestor of the ankles.
	TArray<int32> Common;
	for (int32 L = 0; L < In.Body.Limbs.Num(); ++L)
	{
		TArray<int32> Chain;
		for (int32 B = Ref.FindBoneIndex(In.Body.Limbs[L].Ankle); B != INDEX_NONE; B = Ref.GetParentIndex(B)) Chain.Insert(B, 0);
		if (L == 0) Common = Chain;
		int32 K = 0;
		while (K < Common.Num() && K < Chain.Num() && Common[K] == Chain[K]) ++K;
		Common.SetNum(K);
	}
	Legs.Pelvis = Common.IsEmpty() ? 0 : Common.Last();
	TArray<FTransform> Global;
	Global.SetNum(NB);
	for (int32 B = 0; B < NB; ++B)
	{
		const int32 Parent = Ref.GetParentIndex(B);
		Global[B] = Parent == INDEX_NONE ? Ref.GetRefBonePose()[B] : Ref.GetRefBonePose()[B] * Global[Parent];
	}
	// The legs: every bone at or below a bone on an ankle's chain up to the pelvis; the top of the trunk is the bone the
	// pelvis carries highest in the reference pose, off every leg.
	TSet<int32> Chain;
	for (const FLimb& L : In.Body.Limbs)
	{
		for (int32 C = Ref.FindBoneIndex(L.Ankle); C != INDEX_NONE && C != Legs.Pelvis; C = Ref.GetParentIndex(C)) Chain.Add(C);
	}
	Legs.Top = Legs.Pelvis;
	for (int32 B = 0; B < NB; ++B)
	{
		bool bUnder = false, bLeg = false;
		for (int32 A = B; A != INDEX_NONE; A = Ref.GetParentIndex(A))
		{
			bLeg |= !bUnder && Chain.Contains(A);
			bUnder |= A == Legs.Pelvis;
		}
		if (bUnder && !bLeg && Global[B].GetLocation().Z > Global[Legs.Top].GetLocation().Z) Legs.Top = B;
	}
	// Each ankle's hip (its chain's bone under the pelvis) and the leg's length from it.
	for (int32 P = 0; P < In.Points.Num(); ++P)
	{
		int32 Hip = INDEX_NONE;
		double Reach = 0.0;
		if (In.Body.Limbs[In.PointLimb[P]].Ankle == In.Points[P])
		{
			for (int32 B = In.PointBone[P]; B != INDEX_NONE && Ref.GetParentIndex(B) != INDEX_NONE && B != Legs.Pelvis; B = Ref.GetParentIndex(B))
			{
				if (Ref.GetParentIndex(B) == Legs.Pelvis) { Hip = B; break; }
				Reach += FVector3d::Dist(Global[B].GetLocation(), Global[Ref.GetParentIndex(B)].GetLocation());
			}
		}
		Legs.HipOf.Add(Hip);
		Legs.LegLength.Add(Reach);
	}
	return Legs;
}
} // namespace McpLocomotion
