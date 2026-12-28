// Copyright (c) 2025 EngineWire Contributors

#include "Rig/McpAutoRigSweep.h"

#include "Async/ParallelFor.h"

namespace McpAutoRig
{
void Skin(const FSurface& Surface, const FSkeleton& Skeleton, const TArray<TArray<FInfluence>>& Weights, const TArray<FTransform>& Posed, TArray<FVector3d>& Out)
{
	Out.SetNumUninitialized(Surface.Positions.Num());
	ParallelFor(Surface.Positions.Num(), [&](int32 V)
	{
		const FVector3d P = Surface.Positions[V];
		FVector3d Sum = FVector3d::ZeroVector;
		float Total = 0.0f;
		for (const FInfluence& I : Weights[V])
		{
			const FBone& B = Skeleton.Bones[I.Bone];
			Sum += I.Weight * Posed[I.Bone].TransformPosition(B.Component.InverseTransformPosition(P));
			Total += I.Weight;
		}
		Out[V] = Total > 0.0f ? Sum / Total : P;
	});
}

namespace
{
TArray<FTransform> PoseWith(const FSkeleton& Skeleton, int32 Bone, const FQuat& Turn)
{
	TArray<FTransform> Comp;
	Comp.SetNum(Skeleton.Bones.Num());
	for (int32 I = 0; I < Skeleton.Bones.Num(); ++I)
	{
		const FBone& B = Skeleton.Bones[I];
		FTransform Local = B.Local;
		if (I == Bone) Local.SetRotation(Local.GetRotation() * Turn);
		Comp[I] = B.Parent >= 0 && B.Parent < I ? Local * Comp[B.Parent] : Local;
	}
	return Comp;
}

// The bone's own axis in its local frame: towards its first child, else away from its parent.
FVector3d BoneAxis(const FSkeleton& Skeleton, int32 Bone)
{
	for (int32 I = 0; I < Skeleton.Bones.Num(); ++I)
	{
		if (Skeleton.Bones[I].Parent == Bone && !Skeleton.Bones[I].Local.GetTranslation().IsNearlyZero()) return Skeleton.Bones[I].Local.GetTranslation().GetSafeNormal();
	}
	const FBone& B = Skeleton.Bones[Bone];
	if (!B.Local.GetTranslation().IsNearlyZero()) return B.Local.GetRotation().UnrotateVector(B.Local.GetTranslation()).GetSafeNormal();
	return FVector3d::XAxisVector;
}

double PatchVolume(const TArray<FVector3d>& P, const TArray<int32>& Tris, const TArray<int32>& Region, const FVector3d& O)
{
	double V = 0.0;
	for (int32 T : Region)
	{
		V += ((P[Tris[3 * T]] - O) | ((P[Tris[3 * T + 1]] - O) ^ (P[Tris[3 * T + 2]] - O))) / 6.0;
	}
	return V;
}
} // namespace

TArray<uint8> SidesOf(const FSurface& Surface, const FSkeleton& Skeleton, const TArray<TArray<FInfluence>>& Weights, const TArray<bool>& Carried)
{
	bool bOnePiece = true; // an uneven scale shears what turns under it
	for (int32 I = 0; I < Carried.Num(); ++I) bOnePiece &= !Carried[I] || Skeleton.Bones[I].Component.GetScale3D().AllComponentsEqual(1e-6);
	TArray<uint8> Of, Out;
	for (const TArray<FInfluence>& W : Weights)
	{
		bool bIn = false, bOut = false;
		for (const FInfluence& I : W) (Carried[I.Bone] ? bIn : bOut) |= I.Weight != 0.0f;
		Of.Add(static_cast<uint8>(!bIn ? 2 : (bOut || !bOnePiece ? 0 : 1)));
	}
	for (int32 T = 0; T + 2 < Surface.Triangles.Num(); T += 3)
	{
		const uint8 A = Of[Surface.Triangles[T]];
		Out.Add(A == Of[Surface.Triangles[T + 1]] && A == Of[Surface.Triangles[T + 2]] ? A : uint8(0));
	}
	return Out;
}

void SweepBone(const FSurface& Surface, const FSkeleton& Skeleton, const TArray<TArray<FInfluence>>& Weights, const FSweepOptions& Options, const FSweepRest& Rest,
	const FAnatomy* Anatomy, const TArray<bool>& Carried, const FSweepLimit& Limit, int32 B, FSweepRow& Row)
{
	const int32 NV = Surface.Positions.Num();
	const int32 NT = Surface.Triangles.Num() / 3;
	const double Bend = FMath::DegreesToRadians(Options.BendDeg), Twist = FMath::DegreesToRadians(Options.TwistDeg);
	TArray<bool> InRegion;
	InRegion.Init(false, NV);
	for (int32 V = 0; V < NV; ++V)
	{
		for (const FInfluence& I : Weights[V])
		{
			if (I.Bone == B && I.Weight >= 0.01f) InRegion[V] = true;
		}
	}
	TArray<int32> Region;
	for (int32 T = 0; T < NT; ++T)
	{
		if (InRegion[Surface.Triangles[3 * T]] || InRegion[Surface.Triangles[3 * T + 1]] || InRegion[Surface.Triangles[3 * T + 2]]) Region.Add(T);
	}
	Row.Region = Region.Num();
	const FVector3d Axis = BoneAxis(Skeleton, B);
	TArray<TPair<FString, FQuat>> Poses;
	if (Anatomy)
	{
		// The joint frame in the bone's own space: X along it, Z its flexion axis, Y abduction.
		Row.Class = Anatomy->ClassOf[B];
		const FRange R = RangeFor(Row.Class, Anatomy->bQuadruped);
		const FQuat BoneRot = Skeleton.Bones[B].Component.GetRotation();
		const FQuat Frame = BoneRot.Inverse() * FlexFrame(*Anatomy, Row.Class, BoneRot.RotateVector(Axis));
		const auto Add = [&Poses](const TCHAR* Name, const FVector3d& About, double Deg)
		{
			if (FMath::Abs(Deg) >= 1.0) Poses.Add({FString::Printf(TEXT("%s %+.0f"), Name, Deg), FQuat(About, FMath::DegreesToRadians(Deg))});
		};
		Add(TEXT("flex"), Frame.GetAxisZ(), R.FlexMax);
		Add(TEXT("flex"), Frame.GetAxisZ(), R.FlexMin);
		if (!R.bHinge)
		{
			Add(TEXT("abduct"), Frame.GetAxisY(), R.AbductMax);
			Add(TEXT("abduct"), Frame.GetAxisY(), R.AbductMin);
		}
		Add(TEXT("twist"), Frame.GetAxisX(), R.TwistMax);
		Add(TEXT("twist"), Frame.GetAxisX(), R.TwistMin);
	}
	else
	{
		const FVector3d P1 = (FMath::Abs(Axis.Z) < 0.9 ? Axis ^ FVector3d::ZAxisVector : Axis ^ FVector3d::XAxisVector).GetSafeNormal();
		const FVector3d P2 = (Axis ^ P1).GetSafeNormal();
		Poses = {{TEXT("bend +a"), FQuat(P1, Bend)}, {TEXT("bend -a"), FQuat(P1, -Bend)}, {TEXT("bend +b"), FQuat(P2, Bend)},
			{TEXT("bend -b"), FQuat(P2, -Bend)}, {TEXT("twist +"), FQuat(Axis, Twist)}, {TEXT("twist -"), FQuat(Axis, -Twist)}};
	}
	// Which side of the joint each triangle lies on, by the geometry, not by the weights under test: carried when
	// the bone segment nearest it belongs to the bone or its subtree.
	TArray<bool> bCarriedTri;
	bCarriedTri.SetNum(NT);
	for (int32 T = 0; T < NT; ++T) bCarriedTri[T] = Rest.NearestOwner[T] != INDEX_NONE && Carried[Rest.NearestOwner[T]];
	Row.Poses = Poses.Num();
	const FVector3d RestJoint = Skeleton.Bones[B].Component.GetLocation();
	const double RestVolume = PatchVolume(Surface.Positions, Surface.Triangles, Region, RestJoint);
	// A patch's volume about its joint only means something when the patch nearly closes around it.
	double RestArea = 0.0;
	for (int32 T : Region) RestArea += 0.5 * Rest.RestNormal[T].Size();
	// It holds a volume when it nearly closes (its area-weighted normals nearly cancel, as a tube's or a cap's do)
	// and is not a thin flap (an ear, a fin: its volume is near nothing against its area, and any bend swings it).
	FVector3d NormalSum = FVector3d::ZeroVector;
	for (int32 T : Region) NormalSum += 0.5 * Rest.RestNormal[T];
	const double Scale = FMath::Pow(FMath::Max(RestArea, 1e-12), 1.5);
	Row.bVolumeChecked = NormalSum.Size() < 0.25 * RestArea && FMath::Abs(RestVolume) > 0.01 * Scale;
	McpSpatial::FMesh Posed;
	Posed.Indices = Surface.Triangles;
	TArray<FVector3d>& P = Posed.Positions;
	const TArray<uint8> Sides = Options.bSelfIntersections ? SidesOf(Surface, Skeleton, Weights, Carried) : TArray<uint8>();
	for (const TPair<FString, FQuat>& Pose : Poses)
	{
		if (Options.Stop && Options.Stop->load(std::memory_order_relaxed)) return;
		const TArray<FTransform> Comp = PoseWith(Skeleton, B, Pose.Value);
		Skin(Surface, Skeleton, Weights, Comp, P);
		double Score = 0.0;
		if (Row.bVolumeChecked)
		{
			const double V = PatchVolume(P, Surface.Triangles, Region, Comp[B].GetLocation());
			const double Change = FMath::Abs(V - RestVolume) / FMath::Abs(RestVolume);
			if (Change > Row.Volume) Row.Volume = Change;
			Score = FMath::Max(Score, Change / FMath::Max(Limit.Volume, 1e-6));
		}
		int32 Folded = 0;
		for (int32 T : Region)
		{
			const FVector3d& A = P[Surface.Triangles[3 * T]];
			const FVector3d N = (P[Surface.Triangles[3 * T + 1]] - A) ^ (P[Surface.Triangles[3 * T + 2]] - A);
			const int32 D = Rest.Dominant[T];
			const FVector3d Expected = D >= 0 ? (Comp[D].GetRotation() * Skeleton.Bones[D].Component.GetRotation().Inverse()).RotateVector(Rest.RestNormal[T]) : Rest.RestNormal[T];
			if ((N | Expected) < 0.0 && !Rest.RestNormal[T].IsNearlyZero(1e-12)) ++Folded;
		}
		// Tearing: a triangle whose edge the pose stretches past MaxStretch times its rest length (a seam between
		// two parts weighted to bones that move apart; linear blend skinning across a good transition stretches
		// the outside of a bend well under twice).
		int32 TornCount = 0;
		for (int32 T : Region)
		{
			double Worst = 1.0;
			for (int32 E = 0; E < 3; ++E)
			{
				const int32 A = Surface.Triangles[3 * T + E], Bv = Surface.Triangles[3 * T + (E + 1) % 3];
				const double L0 = FVector3d::Dist(Surface.Positions[A], Surface.Positions[Bv]);
				if (L0 > 1e-9) Worst = FMath::Max(Worst, FVector3d::Dist(P[A], P[Bv]) / L0);
			}
			Row.Stretch = FMath::Max(Row.Stretch, Worst);
			TornCount += Worst > Options.MaxStretch;
		}
		const double TornShare = Region.Num() ? double(TornCount) / Region.Num() : 0.0;
		Row.Torn = FMath::Max(Row.Torn, TornShare);
		Score = FMath::Max(Score, TornShare / FMath::Max(Limit.Torn, 1e-9));
		const double FoldShare = Region.Num() ? double(Folded) / Region.Num() : 0.0;
		Row.Folds = FMath::Max(Row.Folds, FoldShare);
		Score = FMath::Max(Score, FoldShare / FMath::Max(Limit.Folds, 1e-9));
		if (Options.bSelfIntersections)
		{
			int32 Added = 0, Closing = 0;
			for (const TPair<int32, int32>& X : McpSpatial::CrossingTriangles(Posed, Rest.Weld, 100000, Options.Stop, Sides))
			{
				if (Rest.RestPairs.Contains((uint64(FMath::Min(X.Key, X.Value)) << 32) | uint64(FMath::Max(X.Key, X.Value)))) continue;
				if (Options.bSkipRestOverlap && (Rest.RestOverlap.Contains(X.Key) || Rest.RestOverlap.Contains(X.Value))) continue;
				if (bCarriedTri[X.Key] != bCarriedTri[X.Value]) ++Closing;
				else ++Added;
			}
			Row.Crossings = FMath::Max(Row.Crossings, Added);
			Row.Contact = FMath::Max(Row.Contact, Closing);
			if (Added > Limit.Crossings) Score = FMath::Max(Score, 1.0 + Added);
		}
		if (Score >= 1.0 && Row.WorstPose.IsEmpty()) Row.WorstPose = Pose.Key;
	}
}
} // namespace McpAutoRig
