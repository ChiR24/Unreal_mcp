// Copyright (c) 2025 EngineWire Contributors

#include "Rig/McpAutoRigWeights.h"

namespace McpAutoRig
{
namespace
{
double SegmentDistance(const FVector3d& P, const FVector3d& A, const FVector3d& B)
{
	const FVector3d AB = B - A;
	const double L2 = AB.SizeSquared();
	const double T = L2 > 0.0 ? FMath::Clamp(((P - A) | AB) / L2, 0.0, 1.0) : 0.0;
	return FVector3d::Dist(P, A + AB * T);
}
} // namespace

bool PlaceHandles(const FSkeleton& Skeleton, const FWeightOptions& Options, const McpSpatial::FWindingNumber& Winding, const FSolidGrid& Grid, FHandleCells& Cells,
	FWeightResult& Out, FString& OutError, FString& OutCode)
{
	const int32 NB = Skeleton.Bones.Num();
	// Handles: the bones asked for, else every bone whose joint is inside the solid.
	TArray<FVector3d> Joints;
	for (const FBone& B : Skeleton.Bones) Joints.Add(B.Component.GetLocation());
	TArray<double> JointW;
	JointW.SetNumZeroed(NB);
	Winding.QueryMany(Joints, JointW);
	TArray<bool> bHandle;
	bHandle.Init(false, NB);
	for (int32 I = 0; I < NB; ++I)
	{
		const FName Name = Skeleton.Bones[I].Name;
		bHandle[I] = Options.Bones.Num() ? Options.Bones.Contains(Name) : FMath::Abs(JointW[I]) >= 0.5;
		if (Options.Exclude.Contains(Name)) bHandle[I] = false;
	}
	// Rasterize each handle (its segments to its children, or its joint when it has none) into the cells it passes.
	const int32 NU = Grid.Cells.Num();
	TArray<int32>& Owner = Cells.Owner;
	Owner.Init(INDEX_NONE, NU);
	TArray<double> OwnerDist;
	OwnerDist.Init(1e300, NU);
	const double Radius = 0.75 * Grid.H;
	auto Rasterize = [&](int32 Bone, const FVector3d& A, const FVector3d& B)
	{
		FBox3d Box(ForceInit);
		Box += A;
		Box += B;
		Box = Box.ExpandBy(Radius + Grid.H);
		const FVector3d Lo = (Box.Min - Grid.Origin) / Grid.H, Hi = (Box.Max - Grid.Origin) / Grid.H;
		int32 Hit = 0;
		for (int32 Z = FMath::Max(0, FMath::FloorToInt(Lo.Z)); Z <= FMath::Min(Grid.Dims.Z - 1, FMath::CeilToInt(Hi.Z)); ++Z)
			for (int32 Y = FMath::Max(0, FMath::FloorToInt(Lo.Y)); Y <= FMath::Min(Grid.Dims.Y - 1, FMath::CeilToInt(Hi.Y)); ++Y)
				for (int32 X = FMath::Max(0, FMath::FloorToInt(Lo.X)); X <= FMath::Min(Grid.Dims.X - 1, FMath::CeilToInt(Hi.X)); ++X)
				{
					const int32 U = Grid.UnknownAt(FIntVector(X, Y, Z));
					if (U == INDEX_NONE) continue;
					const double D = SegmentDistance(Grid.Center(Grid.Cells[U]), A, B);
					if (D > Radius) continue;
					++Hit;
					// A cell as near two bones (where a child's segment starts) goes to the bone whose joint is nearer.
					const bool bTie = Owner[U] != INDEX_NONE && FMath::Abs(D - OwnerDist[U]) <= 1e-9 * Grid.H;
					if (bTie ? FVector3d::DistSquared(Grid.Center(Grid.Cells[U]), Joints[Bone]) < FVector3d::DistSquared(Grid.Center(Grid.Cells[U]), Joints[Owner[U]]) : D < OwnerDist[U])
					{
						OwnerDist[U] = D;
						Owner[U] = Bone;
					}
				}
		return Hit;
	};
	for (int32 I = 0; I < NB; ++I)
	{
		if (!bHandle[I]) continue;
		const TArray<int32> Kids = Skeleton.Children(I);
		int32 Hit = 0;
		for (int32 C : Kids) Hit += Rasterize(I, Joints[I], Joints[C]);
		if (Kids.Num() == 0) Hit += Rasterize(I, Joints[I], Joints[I]);
		if (Hit == 0)
		{
			// Thinner than a cell: the inside cell nearest the joint.
			int32 Best = INDEX_NONE;
			double BestD = 3.0 * Grid.H;
			for (int32 U = 0; U < NU; ++U)
			{
				const double D = FVector3d::Dist(Grid.Center(Grid.Cells[U]), Joints[I]);
				if (D < BestD && Owner[U] == INDEX_NONE)
				{
					BestD = D;
					Best = U;
				}
			}
			if (Best != INDEX_NONE) Owner[Best] = I;
		}
	}
	// Pieces of the solid no handle reaches carry no weight function (the energy has no minimum there).
	TArray<int32> Component;
	Component.Init(INDEX_NONE, NU);
	TArray<bool> bKeepComponent;
	for (int32 S = 0; S < NU; ++S)
	{
		if (Component[S] != INDEX_NONE) continue;
		const int32 Id = bKeepComponent.Add(false);
		TArray<int32> Stack{S};
		Component[S] = Id;
		while (Stack.Num())
		{
			const int32 U = Stack.Pop();
			bKeepComponent[Id] |= Owner[U] != INDEX_NONE;
			for (int32 N : Grid.Neighbours[U])
			{
				if (Component[N] == INDEX_NONE)
				{
					Component[N] = Id;
					Stack.Add(N);
				}
			}
		}
	}
	TArray<int32>& FreeIndex = Cells.FreeIndex;
	TArray<int32>& FixedIndex = Cells.FixedIndex;
	FreeIndex.Init(INDEX_NONE, NU);
	FixedIndex.Init(INDEX_NONE, NU);
	int32& NFree = Cells.NFree;
	int32& NFixed = Cells.NFixed;
	for (int32 U = 0; U < NU; ++U)
	{
		if (!bKeepComponent[Component[U]])
		{
			++Out.DroppedCells;
			continue;
		}
		if (Owner[U] != INDEX_NONE) FixedIndex[U] = NFixed++;
		else FreeIndex[U] = NFree++;
	}
	TArray<int32>& HandleBones = Cells.HandleBones;
	{
		TSet<int32> Used;
		for (int32 U = 0; U < NU; ++U)
		{
			if (Owner[U] != INDEX_NONE && bKeepComponent[Component[U]]) Used.Add(Owner[U]);
		}
		for (int32 I = 0; I < NB; ++I)
		{
			if (Used.Contains(I)) HandleBones.Add(I);
		}
	}
	if (HandleBones.Num() == 0)
	{
		OutError = TEXT("no bone lies inside the mesh's solid, so none can carry a weight (pass bones to name them)");
		OutCode = TEXT("NO_HANDLES");
		return false;
	}
	Out.Handles = HandleBones;
	Out.Unknowns = NFree;
	Out.ConstrainedCells = NFixed;
	TArray<int32>& Kept = Cells.Kept;
	TArray<int32>& KeptIndex = Cells.KeptIndex;
	KeptIndex.Init(INDEX_NONE, NU);
	for (int32 U = 0; U < NU; ++U)
	{
		if (bKeepComponent[Component[U]]) KeptIndex[U] = Kept.Add(U);
	}





	return true;
}

bool SolveWeights(const FSurface& Surface, const FSkeleton& Skeleton, const FWeightOptions& Options, FWeightResult& Out, FString& OutError, FString& OutCode)
{
	McpSpatial::FWindingNumber Winding;
	Winding.Build(Surface.Positions, Surface.Triangles);
	FSolidGrid Grid;
	if (!BuildSolidGrid(Surface, Winding, Options.Resolution, Grid, OutError))
	{
		OutCode = TEXT("NO_SOLID");
		return false;
	}
	FHandleCells Cells;
	if (!PlaceHandles(Skeleton, Options, Winding, Grid, Cells, Out, OutError, OutCode)) return false;
	TArray<TArray<float>> CellWeight;
	if (!SolveCellWeights(Grid, Cells, Options, CellWeight, Out, OutError, OutCode)) return false;
	SurfaceWeights(Surface, Skeleton, Options, Winding, Grid, Cells, CellWeight, Out);
	return true;
}
} // namespace McpAutoRig
