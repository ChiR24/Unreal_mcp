// Copyright (c) 2025 EngineWire Contributors

#include "Stylized/McpStylizedSkin.h"

namespace McpStylized
{
TArray<FVector3d> SkinSurface(const McpAutoRig::FTarget& T, const TArray<TArray<McpAutoRig::FInfluence>>& W, const TArray<FTransform>& Comp, const TArray<FVector3d>* Rest)
{
	const TArray<FVector3d>& From = Rest ? *Rest : T.Surface.Positions;
	TArray<FVector3d> P;
	P.SetNum(From.Num());
	for (int32 V = 0; V < P.Num(); ++V) P[V] = SkinVertex(T, W[V], Comp, From[V]);
	return P;
}

FVector3d SkinVertex(const McpAutoRig::FTarget& T, const TArray<McpAutoRig::FInfluence>& W, const TArray<FTransform>& Comp, const FVector3d& Rest)
{
	FVector3d Sum = FVector3d::ZeroVector;
	float Total = 0.f;
	for (const McpAutoRig::FInfluence& I : W)
	{
		Sum += I.Weight * Comp[I.Bone].TransformPosition(T.Skeleton.Bones[I.Bone].Component.InverseTransformPosition(Rest));
		Total += I.Weight;
	}
	return Total > 0.f ? Sum / Total : Rest;
}

double RegionVolume(const McpAutoRig::FTarget& T, const TArray<TArray<McpAutoRig::FInfluence>>& W, const TArray<FTransform>& Comp, const TArray<int32>& Region, const FVector3d& O)
{
	TMap<int32, FVector3d> Posed;
	auto At = [&](int32 V) -> FVector3d
	{
		if (const FVector3d* P = Posed.Find(V)) return *P;
		return Posed.Add(V, SkinVertex(T, W[V], Comp, T.Surface.Positions[V]) - O);
	};
	const TArray<int32>& Tris = T.Surface.Triangles;
	double Volume = 0.0;
	for (const int32 Tr : Region) Volume += (At(Tris[3 * Tr]) | (At(Tris[3 * Tr + 1]) ^ At(Tris[3 * Tr + 2]))) / 6.0;
	return Volume;
}

double HoldVolume(const TArray<int32>& Parents, const FChain& Chain, double S, const FVector3d& Axis, const TArray<FTransform>& Local, const TArray<FTransform>& Comp, TFunctionRef<double(const TArray<FTransform>&)> Change)
{
	constexpr double Tolerance = 1e-4, MaxThin = 3.0;
	auto Try = [&](double Thin) { TArray<FTransform> L = Local, C = Comp; StretchPose(Parents, Chain, S, Axis, Thin, L, C); return Change(C); };
	if (FMath::IsNearlyEqual(S, 1.0)) return 0.5;
	double Lo = 0.5, FLo = Try(Lo);
	if (FMath::Abs(FLo) <= Tolerance) return Lo;
	// The region's volume moves one way with Thin (thinner across as the chain stretches): bracket the root from the
	// rigid 1/2 towards the side it lies on, then bisect it.
	double Hi = FLo * (S > 1.0 ? 1.0 : -1.0) > 0.0 ? MaxThin : 0.0, FHi = Try(Hi);
	if (FLo * FHi > 0.0) return FMath::Abs(FHi) < FMath::Abs(FLo) ? Hi : Lo;   // out of reach: the nearest end
	for (int32 It = 0; It < 40 && FMath::Abs(Hi - Lo) > 1e-6; ++It)
	{
		const double Mid = 0.5 * (Lo + Hi), FMid = Try(Mid);
		if (FMath::Abs(FMid) <= Tolerance) return Mid;
		if (FMid * FLo > 0.0) { Lo = Mid; FLo = FMid; } else { Hi = Mid; FHi = FMid; }
	}
	return FMath::Abs(FLo) < FMath::Abs(FHi) ? Lo : Hi;
}

void ComposePose(const TArray<int32>& Parents, const TArray<FTransform>& Local, TArray<FTransform>& Comp)
{
	Comp.SetNum(Local.Num());
	for (int32 B = 0; B < Local.Num(); ++B) Comp[B] = Parents[B] == INDEX_NONE ? Local[B] : Local[B] * Comp[Parents[B]];
}

namespace
{
// The local axis (0, 1, 2) a bone's child lies along.
int32 AxisOf(const FVector3d& ChildTranslation)
{
	const FVector3d A = ChildTranslation.GetAbs();
	return A.X >= A.Y && A.X >= A.Z ? 0 : (A.Y >= A.Z ? 1 : 2);
}

// A component-space transform held by a bone of Parent's pose: its local transform under the engine's composition
// (rotation Parent.R * L.R, scale L.S * Parent.S, location Parent.T + Parent.R (Parent.S * L.T)).
FTransform LocalUnder(const FTransform& Parent, const FQuat& Rotation, const FVector3d& Location, const FVector3d& Scale)
{
	const FVector3d PS = Parent.GetScale3D();
	FTransform L;
	L.SetRotation((Parent.GetRotation().Inverse() * Rotation).GetNormalized());
	L.SetScale3D(Scale / PS);
	L.SetTranslation(Parent.GetRotation().UnrotateVector(Location - Parent.GetLocation()) / PS);
	return L;
}
} // namespace

void StretchPose(const TArray<int32>& Parents, const FChain& Chain, double S, const FVector3d& AxisIn, double Thin, TArray<FTransform>& Local, TArray<FTransform>& Comp)
{
	const int32 N = Chain.Bones.Num();
	if (N < 2 || S <= 0.0) return;
	const FVector3d P0 = Comp[Chain.Bones[0]].GetLocation();
	FVector3d A = AxisIn.GetSafeNormal();
	if (A.IsNearlyZero()) A = (Comp[Chain.Bones.Last()].GetLocation() - P0).GetSafeNormal();
	if (A.IsNearlyZero()) return;
	const double Across = FMath::Pow(S, -Thin);
	auto Map = [&](const FVector3d& V) { const double Along = V | A; return S * Along * A + Across * (V - Along * A); };
	TArray<FVector3d> P;
	TArray<FQuat> R;
	TArray<FVector3d> Scale;
	for (int32 I = 0; I < N; ++I) P.Add(P0 + Map(Comp[Chain.Bones[I]].GetLocation() - P0));
	for (int32 I = 0; I < N; ++I)
	{
		const FTransform& C = Comp[Chain.Bones[I]];
		if (I == N - 1)
		{
			R.Add(C.GetRotation());
			Scale.Add(FVector3d::OneVector);
			break;
		}
		const FVector3d D = Comp[Chain.Bones[I + 1]].GetLocation() - C.GetLocation();
		const FVector3d D2 = Map(D);
		const double Sigma = D.Size() > 1e-6 ? D2.Size() / D.Size() : 1.0;
		R.Add((FQuat::FindBetweenVectors(D, D2) * C.GetRotation()).GetNormalized());
		const double Cross = FMath::Pow(Sigma, -Thin);
		FVector3d Sc(Cross);
		Sc[AxisOf(Local[Chain.Bones[I + 1]].GetTranslation())] = Sigma;
		Scale.Add(Sc);
	}
	// Each chain bone's local transform under its (new) parent, then every other child of a chain bone set back to
	// its own size (its place still rides the stretched parent).
	TSet<int32> InChain(Chain.Bones);
	TArray<FTransform> NewComp;
	NewComp.SetNum(N);
	for (int32 I = 0; I < N; ++I)
	{
		const int32 B = Chain.Bones[I];
		const FTransform& Parent = I == 0 ? (Parents[B] == INDEX_NONE ? FTransform::Identity : Comp[Parents[B]]) : NewComp[I - 1];
		Local[B] = LocalUnder(Parent, R[I], P[I], Scale[I]);
		NewComp[I] = Local[B] * Parent;
	}
	for (int32 C = 0; C < Parents.Num(); ++C)
	{
		const int32 Index = Chain.Bones.IndexOfByKey(Parents[C]);
		if (Index == INDEX_NONE || InChain.Contains(C)) continue;
		const FVector3d Unscaled = Comp[C].GetScale3D();
		Local[C].SetScale3D(Unscaled / NewComp[Index].GetScale3D());
	}
	ComposePose(Parents, Local, Comp);
}
} // namespace McpStylized
