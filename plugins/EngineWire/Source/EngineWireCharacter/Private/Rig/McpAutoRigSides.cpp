// Copyright (c) 2025 EngineWire Contributors
//
// Left and right for a skeleton whose mesh gave no mirror plane. FindMirror wants nearly every vertex mirrored to within
// a thousandth of the mesh, which a costume, a prop modelled on or a sculpted asymmetry breaks; the limbs then had no
// side, and compile_ragdoll shared one thigh's Dempster fraction between both thighs. The skeleton still pairs its
// limbs: the legs hang together from the hips, the shoulders (or arms) from the chest.

#include "Rig/McpAutoRig.h"

namespace McpAutoRig
{
void SideChainsWithoutMirror(const FSkeleton& Skeleton, TArray<FChain>& Chains, double Body)
{
	auto Root = [&](const FChain& C) { return Skeleton.Bones[C.Bones[0]].Component.GetLocation(); };
	// Limbs hanging from one bone: two legs at the hips, two shoulders at the chest, eight legs at a spider's thorax.
	TMap<TPair<FString, int32>, TArray<int32>> Groups;
	for (int32 C = 0; C < Chains.Num(); ++C)
	{
		const FString& Kind = Chains[C].Kind;
		if (Chains[C].Bones.Num() > 0 && (Kind == TEXT("leg") || Kind == TEXT("shoulder") || Kind == TEXT("arm")))
		{
			Groups.FindOrAdd(TPair<FString, int32>(Kind, Skeleton.Bones[Chains[C].Bones[0]].Parent)).Add(C);
		}
	}
	// One lateral axis for the whole body, the one its groups spread along most, so every pair reads its sides the same
	// way; each limb is on the side of its group's centre its root lies (larger coordinate +1, as across a mirror plane).
	TMap<TPair<FString, int32>, FVector3d> Centre;
	FVector3d Spread = FVector3d::ZeroVector;
	for (const TPair<TPair<FString, int32>, TArray<int32>>& G : Groups)
	{
		if (G.Value.Num() < 2) continue;
		FVector3d Mid = FVector3d::ZeroVector;
		for (int32 C : G.Value) Mid += Root(Chains[C]);
		Mid /= G.Value.Num();
		for (int32 C : G.Value) Spread += (Root(Chains[C]) - Mid).GetAbs();
		Centre.Add(G.Key, Mid);
	}
	if (Centre.Num() > 0)
	{
		const int32 Axis = Spread.X >= Spread.Y && Spread.X >= Spread.Z ? 0 : (Spread.Y >= Spread.Z ? 1 : 2);
		const double Tolerance = 1e-2 * FMath::Max(1.0, Body);
		for (const TPair<TPair<FString, int32>, FVector3d>& G : Centre)
		{
			for (int32 C : Groups[G.Key])
			{
				const double D = Root(Chains[C])[Axis] - G.Value[Axis];
				Chains[C].Side = FMath::Abs(D) < Tolerance ? 0 : (D > 0.0 ? 1 : -1);
			}
		}
	}
	// What hangs below a sided limb is on its side: an arm below its shoulder, the fingers below a hand. Parents come
	// before their children in the list.
	for (FChain& C : Chains)
	{
		if (C.Side == 0 && Chains.IsValidIndex(C.Parent)) C.Side = Chains[C.Parent].Side;
	}
}
} // namespace McpAutoRig
