// Copyright (c) 2025 EngineWire Contributors
// fit_skeleton's mirror pairs under their caps: each pair placed as exact mirror images with each joint within its cap
// of where it came from, as near as both allow to the pair's symmetrized fit.

#include "Rig/McpAutoRig.h"

namespace McpAutoRig
{
namespace
{
FVector3d IntoBall(const FVector3d& P, const FVector3d& Centre, double Radius)
{
	const FVector3d V = P - Centre;
	const double Length = V.Size();
	return Length <= Radius ? P : Centre + V * (Radius / Length);
}
} // namespace

bool NearestInLens(const FVector3d& S, const FVector3d& A, double Ra, const FVector3d& B, double Rb, double Eps, FVector3d& Out)
{
	const double D = FVector3d::Dist(A, B);
	if (D > Ra + Rb + Eps) return false;
	const auto In = [Eps](const FVector3d& P, const FVector3d& Centre, double Radius) { return FVector3d::Dist(P, Centre) <= Radius + Eps; };
	// The lens is convex, so the point nearest S is S itself, or S's nearest point on one ball when that lies in the
	// other, or else (both bounds hold there) the nearest point of the circle where the two spheres cross.
	for (const FVector3d& P : {S, IntoBall(S, A, Ra), IntoBall(S, B, Rb)})
	{
		if (In(P, A, Ra) && In(P, B, Rb))
		{
			Out = P;
			return true;
		}
	}
	if (D <= Eps)
	{
		// Concentric balls: the smaller is the lens (only reached by rounding, the smaller's nearest point lies in both).
		Out = Ra <= Rb ? IntoBall(S, A, Ra) : IntoBall(S, B, Rb);
		return true;
	}
	const FVector3d N = (B - A) / D;
	const double Along = FMath::Clamp((D * D + Ra * Ra - Rb * Rb) / (2.0 * D), -Ra, Ra);
	const FVector3d Centre = A + N * Along;
	FVector3d Across = (S - Centre) - ((S - Centre) | N) * N;
	if (Across.IsNearlyZero()) Across = N ^ (FMath::Abs(N.X) < 0.9 ? FVector3d::XAxisVector : FVector3d::YAxisVector);
	Out = Centre + Across.GetSafeNormal() * FMath::Sqrt(FMath::Max(0.0, Ra * Ra - Along * Along));
	return true;
}

bool PlaceMirrorPair(const FMirror& Mirror, int32 Bone, int32 Pair, const TArray<FVector3d>& From, const TArray<double>& Caps, const TArray<FVector3d>& Fit, double Eps,
	TArray<FVector3d>& Out)
{
	if (Bone == Pair)
	{
		// A bone on the plane stays on it: within its cap, the plane is a disk about the joint's foot on it.
		const double Off = FMath::Abs(From[Bone][Mirror.Axis] - Mirror.Plane);
		if (Off > Caps[Bone] + Eps) return false;
		FVector3d Foot = From[Bone], Wanted = Fit[Bone];
		Foot[Mirror.Axis] = Mirror.Plane;
		Wanted[Mirror.Axis] = Mirror.Plane;
		Out[Bone] = IntoBall(Wanted, Foot, FMath::Sqrt(FMath::Max(0.0, FMath::Square(Caps[Bone]) - Off * Off)));
		Out[Bone][Mirror.Axis] = Mirror.Plane;
		return true;
	}
	// Bone at P and its pair at P's image keep both caps when P is within Bone's cap of where Bone was and within the
	// pair's cap of the image of where the pair was: the lens of those two balls, nearest the average of the two fits.
	const FVector3d Wanted = 0.5 * (Fit[Bone] + Mirror.Reflect(Fit[Pair]));
	FVector3d P;
	if (!NearestInLens(Wanted, From[Bone], Caps[Bone], Mirror.Reflect(From[Pair]), Caps[Pair], Eps, P)) return false;
	Out[Bone] = P;
	Out[Pair] = Mirror.Reflect(P);
	return true;
}

void MirrorJoints(const FMirror& Mirror, TFunctionRef<bool(int32 Bone)> Listed, const TArray<bool>& bFitted, const TArray<FVector3d>& From, double Eps, TArray<double>& Caps,
	TArray<FVector3d>& Joints, TArray<bool>& bPaired, TArray<int32>& Unmirrored)
{
	TArray<FVector3d> Sym = Joints;
	for (int32 I = 0; I < Mirror.Bone.Num(); ++I)
	{
		const int32 M = Mirror.Bone[I];
		if (M == INDEX_NONE || !Listed(I) || (!bFitted[I] && !bFitted[M])) continue;
		if (Mirror.Bone[M] != I)
		{
			// One to one: a pair is two joints, each the other's nearest image. A joint whose nearest image is paired with
			// another joint (two joints on one side near one on the other) has no mirror to keep: it stays where it was,
			// and is named, so no pair ever places it.
			bPaired[I] = true;
			Sym[I] = From[I];
			Unmirrored.AddUnique(I);
			continue;
		}
		if (M < I || !Listed(M)) continue;
		if (!bFitted[I]) Caps[I] = Caps[M];
		if (!bFitted[M]) Caps[M] = Caps[I];
		bPaired[I] = bPaired[M] = true;
		if (PlaceMirrorPair(Mirror, I, M, From, Caps, Joints, Eps, Sym)) continue;
		// Defined for a pair no placement mirrors within both caps: both stay where they were, and are named.
		Sym[I] = From[I];
		Sym[M] = From[M];
		Unmirrored.AddUnique(I);
		Unmirrored.AddUnique(M);
	}
	Joints = Sym;
}
} // namespace McpAutoRig
