// Copyright (c) 2025 EngineWire Contributors
//
// The auto-rig's chain classifier: the skeleton's bones read as spine, legs, arms, tail and the rest from the tree's shape and
// the solid around it.

#include "Rig/McpAutoRig.h"

namespace McpAutoRig
{
namespace
{
struct FTree
{
	const FSkeleton* Skeleton = nullptr;
	TArray<bool> bDeform;
	TArray<TArray<int32>> Kids;   // deform children (through non-deform bones between)
	TArray<int32> Count;          // deform bones in the subtree, itself included
	TArray<double> Reach;         // the longest joint-to-joint path down the subtree
	TArray<int32> Next;           // the child that path takes

	FVector3d Joint(int32 B) const { return Skeleton->Bones[B].Component.GetLocation(); }

	void Build(const FSkeleton& InSkeleton, const TArray<bool>& bInside)
	{
		Skeleton = &InSkeleton;
		const int32 N = InSkeleton.Bones.Num();
		bDeform.Init(true, N);
		if (bInside.Num() == N)
		{
			bool bAny = false;
			for (bool B : bInside) bAny |= B;
			if (bAny)
			{
				// A joint inside the body deforms; so does one on the path between two inside joints, as a thin
				// limb's joint (a dog's hock) can sit on or just outside the surface. Helpers outside the body
				// (IK targets, a root on the floor) have no inside joint on both sides and stay out.
				TArray<bool> bBelow = bInside;
				for (int32 I = N - 1; I >= 0; --I)
				{
					const int32 P = InSkeleton.Bones[I].Parent;
					if (P != INDEX_NONE && bBelow[I]) bBelow[P] = true;
				}
				TArray<bool> bAbove;
				bAbove.Init(false, N);
				for (int32 I = 0; I < N; ++I)
				{
					const int32 P = InSkeleton.Bones[I].Parent;
					bAbove[I] = P != INDEX_NONE && (bInside[P] || bAbove[P]);
					bDeform[I] = bInside[I] || (bAbove[I] && bBelow[I]);
				}
			}
		}
		Kids.SetNum(N);
		for (int32 I = 0; I < N; ++I)
		{
			if (!bDeform[I]) continue;
			int32 P = InSkeleton.Bones[I].Parent;
			while (P != INDEX_NONE && !bDeform[P]) P = InSkeleton.Bones[P].Parent;
			if (P != INDEX_NONE) Kids[P].Add(I);
		}
		Count.Init(0, N);
		Reach.Init(0.0, N);
		Next.Init(INDEX_NONE, N);
		// Children come after parents in a reference skeleton, so one backward pass sums the subtrees.
		for (int32 I = N - 1; I >= 0; --I)
		{
			if (!bDeform[I]) continue;
			Count[I] += 1;
			for (int32 C : Kids[I])
			{
				Count[I] += Count[C];
				const double R = FVector3d::Dist(Joint(C), Joint(I)) + Reach[C];
				if (R > Reach[I])
				{
					Reach[I] = R;
					Next[I] = C;
				}
			}
		}
	}

	bool IsRoot(int32 I) const
	{
		if (!bDeform[I]) return false;
		int32 P = Skeleton->Bones[I].Parent;
		while (P != INDEX_NONE && !bDeform[P]) P = Skeleton->Bones[P].Parent;
		return P == INDEX_NONE;
	}

	// How far a child's chain reaches from I: the joint-to-joint path through it.
	double ReachThrough(int32 I, int32 C) const { return FVector3d::Dist(Joint(C), Joint(I)) + Reach[C]; }

	// A bone the body branches at: two or more children carrying chains of their own. Leaf side bones do not count, nor
	// do short side chains that end inside the bone's own segment (twist and corrective helpers on an upper arm reach a
	// fifth of what the forearm does): a branch reaches at least a third as far as the longest child.
	bool Branches(int32 I) const
	{
		double Longest = 0.0;
		for (int32 C : Kids[I]) if (Count[C] >= 2) Longest = FMath::Max(Longest, ReachThrough(I, C));
		int32 Real = 0;
		for (int32 C : Kids[I]) Real += Count[C] >= 2 && ReachThrough(I, C) >= Longest / 3.0;
		return Real >= 2;
	}

	// From Start down the longest path, stopping after the first branching bone (or at the leaf).
	TArray<int32> PathToBranch(int32 Start) const
	{
		TArray<int32> Out{Start};
		int32 B = Start;
		while (!Branches(B) && Next[B] != INDEX_NONE)
		{
			B = Next[B];
			Out.Add(B);
		}
		return Out;
	}

	FVector3d End(int32 Start) const
	{
		int32 B = Start;
		while (Next[B] != INDEX_NONE) B = Next[B];
		return Joint(B);
	}
};
} // namespace

TArray<FChain> ClassifyChains(const FSkeleton& Skeleton, const TArray<bool>& bInside, const FMirror& Mirror)
{
	TArray<FChain> Out;
	FTree T;
	T.Build(Skeleton, bInside);
	const int32 N = Skeleton.Bones.Num();
	int32 Hips = INDEX_NONE;
	for (int32 I = 0; I < N; ++I)
	{
		if (T.IsRoot(I) && (Hips == INDEX_NONE || T.Count[I] > T.Count[Hips])) Hips = I;
	}
	if (Hips == INDEX_NONE) return Out;
	// The hips are where the body splits into its spine and legs: walk down the biggest subtree from the root to the
	// first bone with three or more chains of real length (at least a tenth of the body's reach), past a root-motion
	// bone and past helper chains beside the pelvis (IK targets, which reach little or hang off the root). A body with
	// no such bone (a snake, a tentacle) keeps its root, a single-child root walked down to its first branch.
	{
		const double Body = T.Reach[Hips];
		auto RealChains = [&](int32 B)
		{
			int32 Real = 0;
			for (int32 C : T.Kids[B]) Real += T.Count[C] >= 2 && FVector3d::Dist(T.Joint(C), T.Joint(B)) + T.Reach[C] >= 0.1 * Body;
			return Real;
		};
		int32 Walk = Hips;
		while (RealChains(Walk) < 3 && T.Kids[Walk].Num() > 0)
		{
			int32 Biggest = T.Kids[Walk][0];
			for (int32 C : T.Kids[Walk]) Biggest = T.Count[C] > T.Count[Biggest] ? C : Biggest;
			Walk = Biggest;
		}
		if (RealChains(Walk) >= 3) Hips = Walk;
		else while (T.Kids[Hips].Num() == 1 && T.Count[T.Kids[Hips][0]] >= 2 && !T.Branches(Hips)) Hips = T.Kids[Hips][0];
	}
	TSet<int32> Used;
	auto SideOf = [&](int32 B)
	{
		if (Mirror.Axis == INDEX_NONE) return 0;
		const double D = T.Joint(B)[Mirror.Axis] - Mirror.Plane;
		return FMath::Abs(D) < 1e-3 * FMath::Max(1.0, T.Reach[Hips]) ? 0 : (D > 0 ? 1 : -1);
	};
	auto Add = [&](const FString& Kind, const TArray<int32>& Bones, int32 Parent)
	{
		FChain C;
		C.Kind = Kind;
		C.Bones = Bones;
		C.Parent = Parent;
		C.Side = SideOf(Bones[0]);
		for (int32 B : Bones) Used.Add(B);
		return Out.Add(C);
	};
	// The spine: the hips' child subtree with the most bones.
	int32 SpineChild = INDEX_NONE;
	for (int32 C : T.Kids[Hips])
	{
		if (SpineChild == INDEX_NONE || T.Count[C] > T.Count[SpineChild]) SpineChild = C;
	}
	if (SpineChild == INDEX_NONE) return Out;
	TArray<int32> SpineBones{Hips};
	SpineBones.Append(T.PathToBranch(SpineChild));
	const int32 Chest = SpineBones.Last();
	const FVector3d SpineDir = (T.Joint(Chest) - T.Joint(Hips)).GetSafeNormal();
	const bool bUpright = SpineDir.Z > 0.5;
	const int32 Spine = Add(TEXT("spine"), SpineBones, INDEX_NONE);
	// Legs and tails at the hips.
	for (int32 C : T.Kids[Hips])
	{
		if (C == SpineChild || T.Count[C] < 2) continue;
		const FVector3d D = T.End(C) - T.Joint(Hips);
		TArray<int32> Path{C};
		for (int32 B = C; T.Next[B] != INDEX_NONE;) Path.Add(B = T.Next[B]);
		Add(D.Z < -0.3 * D.Size() ? TEXT("leg") : TEXT("tail"), Path, Spine);
	}
	// At the chest: the neck reaches farthest along the spine; the others are arms (front legs on a level spine).
	int32 NeckChild = INDEX_NONE;
	double Best = -1e300;
	for (int32 C : T.Kids[Chest])
	{
		if (T.Count[C] < 2) continue;
		const double Along = (T.End(C) - T.Joint(Chest)) | SpineDir;
		if (Along > Best)
		{
			Best = Along;
			NeckChild = C;
		}
	}
	for (int32 C : T.Kids[Chest])
	{
		if (T.Count[C] < 2 || C == NeckChild) continue;
		const FVector3d D = T.End(C) - T.Joint(Chest);
		if (!bUpright && D.Z < -0.3 * D.Size())
		{
			TArray<int32> Path{C};
			for (int32 B = C; T.Next[B] != INDEX_NONE;) Path.Add(B = T.Next[B]);
			Add(TEXT("leg"), Path, Spine);
			continue;
		}
		TArray<int32> ArmPath = T.PathToBranch(C);
		int32 Parent = Spine;
		// A first bone shorter than the next, before at least three more, is a shoulder (clavicle).
		if (ArmPath.Num() >= 4 && FVector3d::Dist(T.Joint(ArmPath[1]), T.Joint(ArmPath[0])) < FVector3d::Dist(T.Joint(ArmPath[2]), T.Joint(ArmPath[1])))
		{
			Parent = Add(TEXT("shoulder"), {ArmPath[0]}, Spine);
			ArmPath.RemoveAt(0);
		}
		const int32 Arm = Add(TEXT("arm"), ArmPath, Parent);
		const int32 Hand = ArmPath.Last();
		for (int32 F : T.Kids[Hand])
		{
			if (T.Count[F] < 2) continue;
			TArray<int32> Path{F};
			for (int32 B = F; T.Next[B] != INDEX_NONE;) Path.Add(B = T.Next[B]);
			Add(TEXT("finger"), Path, Arm);
		}
	}
	if (NeckChild != INDEX_NONE)
	{
		Add(TEXT("neck"), T.PathToBranch(NeckChild), Spine);
	}
	// Whatever chains are left (ears, jaws, tentacles) hang from the chain of their nearest classified ancestor.
	for (int32 I = 0; I < N; ++I)
	{
		if (!T.bDeform[I] || Used.Contains(I) || T.Count[I] < 2) continue;
		int32 P = Skeleton.Bones[I].Parent;
		while (P != INDEX_NONE && !Used.Contains(P)) P = Skeleton.Bones[P].Parent;
		if (P == INDEX_NONE) continue;
		int32 Owner = INDEX_NONE;
		for (int32 K = 0; K < Out.Num() && Owner == INDEX_NONE; ++K)
		{
			if (Out[K].Bones.Contains(P)) Owner = K;
		}
		TArray<int32> Path{I};
		for (int32 B = I; T.Next[B] != INDEX_NONE && !Used.Contains(T.Next[B]);) Path.Add(B = T.Next[B]);
		Add(TEXT("chain"), Path, Owner);
	}
	if (Mirror.Axis == INDEX_NONE) SideChainsWithoutMirror(Skeleton, Out, T.Reach[Hips]);
	return Out;
}
} // namespace McpAutoRig
