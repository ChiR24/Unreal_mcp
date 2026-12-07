// Copyright (c) 2025 EngineWire Contributors

#include "Rig/McpAutoRig.h"

#include "Spatial/PointHashGrid3.h"

namespace McpAutoRig
{
void FSkeleton::Resolve()
{
	for (int32 I = 0; I < Bones.Num(); ++I)
	{
		FBone& B = Bones[I];
		B.Component = Bones.IsValidIndex(B.Parent) && B.Parent < I ? B.Local * Bones[B.Parent].Component : B.Local;
	}
}

TArray<int32> FSkeleton::Children(int32 Bone) const
{
	TArray<int32> Out;
	for (int32 I = 0; I < Bones.Num(); ++I)
	{
		if (Bones[I].Parent == Bone) Out.Add(I);
	}
	return Out;
}

int32 FSkeleton::Find(FName Name) const
{
	for (int32 I = 0; I < Bones.Num(); ++I)
	{
		if (Bones[I].Name == Name) return I;
	}
	return INDEX_NONE;
}

FMirror FindMirror(const FSurface& Surface, const FSkeleton& Skeleton, double MinMatched)
{
	FMirror Best;
	FBox3d Bounds(ForceInit);
	for (const FVector3d& P : Surface.Positions) Bounds += P;
	if (!Bounds.IsValid || Surface.Positions.Num() < 4) return Best;
	const double Diagonal = FMath::Max(Bounds.GetSize().Size(), 1e-6);
	const double Tol = 1e-3 * Diagonal;
	const FVector3d Centre = Bounds.GetCenter();
	UE::Geometry::TPointHashGrid3d<int32> Hash(FMath::Max(Tol * 4.0, 1e-6), INDEX_NONE);
	for (int32 I = 0; I < Surface.Positions.Num(); ++I) Hash.InsertPointUnsafe(I, Surface.Positions[I]);
	for (int32 Axis = 0; Axis < 3; ++Axis)
	{
		FMirror M;
		M.Axis = Axis;
		M.Plane = Centre[Axis];
		M.Vertex.Init(INDEX_NONE, Surface.Positions.Num());
		int32 Found = 0;
		for (int32 I = 0; I < Surface.Positions.Num(); ++I)
		{
			const FVector3d Q = M.Reflect(Surface.Positions[I]);
			const TPair<int32, double> Hit = Hash.FindNearestInRadius(Q, Tol, [&](const int32& J) { return FVector3d::DistSquared(Surface.Positions[J], Q); });
			if (Hit.Key != INDEX_NONE)
			{
				M.Vertex[I] = Hit.Key;
				++Found;
			}
		}
		M.Matched = double(Found) / Surface.Positions.Num();
		if (M.Matched < MinMatched || M.Matched <= Best.Matched) continue;
		// Bones: the joint nearest each joint's reflection. The plane holds only if the map keeps the tree (a bone's
		// mirror has its parent's mirror for parent); a bone with no mirror (a gun bone on one side) is left out.
		const double JointTol = 1e-2 * Diagonal;
		M.Bone.Init(INDEX_NONE, Skeleton.Bones.Num());
		int32 Unmatched = 0;
		for (int32 I = 0; I < Skeleton.Bones.Num(); ++I)
		{
			const FVector3d Q = M.Reflect(Skeleton.Bones[I].Component.GetLocation());
			double BestD = JointTol;
			for (int32 J = 0; J < Skeleton.Bones.Num(); ++J)
			{
				const double D = FVector3d::Dist(Skeleton.Bones[J].Component.GetLocation(), Q);
				if (D < BestD || (D == BestD && J == I))
				{
					BestD = D;
					M.Bone[I] = J;
				}
			}
			Unmatched += M.Bone[I] == INDEX_NONE;
		}
		bool bTree = Unmatched <= Skeleton.Bones.Num() / 10;
		for (int32 I = 0; I < Skeleton.Bones.Num() && bTree; ++I)
		{
			const int32 Mi = M.Bone[I];
			if (Mi == INDEX_NONE) continue;
			const int32 P = Skeleton.Bones[I].Parent, Pm = Skeleton.Bones[Mi].Parent;
			const bool bRoots = P == INDEX_NONE && Pm == INDEX_NONE;
			bTree = bRoots || (P != INDEX_NONE && (M.Bone[P] == Pm || M.Bone[P] == INDEX_NONE));
		}
		if (bTree) Best = MoveTemp(M);
	}
	return Best;
}

TArray<FTransform> LocalsForJoints(const FSkeleton& Skeleton, const TArray<FVector3d>& Joints)
{
	TArray<FTransform> Component, Local;
	Component.SetNum(Skeleton.Bones.Num());
	Local.SetNum(Skeleton.Bones.Num());
	for (int32 I = 0; I < Skeleton.Bones.Num(); ++I)
	{
		const FBone& B = Skeleton.Bones[I];
		Component[I] = B.Component;
		Component[I].SetLocation(Joints[I]);
		Local[I] = B.Parent >= 0 && B.Parent < I ? Component[I].GetRelativeTransform(Component[B.Parent]) : Component[I];
		// The local rotation and scale are the reference pose's own; only where the joint sits changes.
		Local[I].SetRotation(B.Local.GetRotation());
		Local[I].SetScale3D(B.Local.GetScale3D());
	}
	return Local;
}
} // namespace McpAutoRig
