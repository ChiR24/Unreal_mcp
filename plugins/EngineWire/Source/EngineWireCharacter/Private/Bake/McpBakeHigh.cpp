// Copyright (c) 2025 EngineWire Contributors

#include "Bake/McpBakeRequest.h"

#include "MeshAdapter.h"
#include "Spatial/MeshAABBTree3.h"

namespace McpBake
{
using FAdapter = UE::Geometry::TIndexMeshArrayAdapter<int32, double, FVector3d>;

struct FHigh::FTree
{
	FAdapter Adapter;
	UE::Geometry::TMeshAABBTree3<FAdapter> Bvh;
};

FHigh::FHigh(const McpSpatial::FMesh& Mesh, const std::atomic<bool>* Stop)
{
	auto Stopped = [Stop](int32 Index) { return Index % 65536 == 0 && Stop && Stop->load(std::memory_order_relaxed); };
	// Weld coincident vertices (Unreal splits them at seams) so curvature sees one surface.
	TMap<FIntVector, int32> Weld;
	TArray<int32> Remap;
	Remap.SetNumUninitialized(Mesh.Positions.Num());
	for (int32 V = 0; V < Mesh.Positions.Num(); ++V)
	{
		if (Stopped(V)) return;
		const FVector3d& P = Mesh.Positions[V];
		const FIntVector Key(FMath::RoundToInt32(P.X * 1e4), FMath::RoundToInt32(P.Y * 1e4), FMath::RoundToInt32(P.Z * 1e4));
		int32& Id = Weld.FindOrAdd(Key, INDEX_NONE);
		if (Id == INDEX_NONE) Id = Positions.Add(P);
		Remap[V] = Id;
	}
	Indices.Reserve(Mesh.Indices.Num());
	for (const int32 I : Mesh.Indices) Indices.Add(Remap[I]);
	Groups = Mesh.TriGroups;
	CornerNormals.SetNumUninitialized(Indices.Num());
	TArray<FVector3d> VertexNormals;
	VertexNormals.Init(FVector3d::ZeroVector, Positions.Num());
	for (int32 T = 0; T * 3 < Indices.Num(); ++T)
	{
		if (Stopped(T)) return;
		const FVector3d Face = (Positions[Indices[T * 3 + 1]] - Positions[Indices[T * 3]]) ^ (Positions[Indices[T * 3 + 2]] - Positions[Indices[T * 3]]);
		for (int32 C = 0; C < 3; ++C) VertexNormals[Indices[T * 3 + C]] += Face;
	}
	for (FVector3d& N : VertexNormals) N = N.GetSafeNormal();
	for (int32 C = 0; C < Indices.Num(); ++C)
	{
		if (Stopped(C)) return;
		const bool bProp = Mesh.NormalProp >= 0 && Mesh.CornerProps.Num() >= (C + 1) * Mesh.NumCornerProps;
		const double* Props = bProp ? &Mesh.CornerProps[C * Mesh.NumCornerProps + Mesh.NormalProp] : nullptr;
		const FVector3d N = Props ? FVector3d(Props[0], Props[1], Props[2]).GetSafeNormal() : FVector3d::ZeroVector;
		CornerNormals[C] = N.IsNearlyZero() ? VertexNormals[Indices[C]] : N;
	}
	VertexCurvature = MeanCurvature(Positions, Indices, VertexNormals, Stop);
	if (Stopped(0)) return;
	Bounds = FBox3d(Positions);
	Tree = MakeUnique<FTree>();
	Tree->Adapter.SetSources(&Positions, &Indices);
	Tree->Bvh.SetMesh(&Tree->Adapter, true);
}

FHigh::~FHigh() = default;

bool FHigh::Hit(const FVector3d& Origin, const FVector3d& Dir, double MaxT, double& OutT, int32& OutTri, FVector3d& OutBary) const
{
	UE::Geometry::IMeshSpatial::FQueryOptions Options;
	Options.MaxDistance = MaxT;
	OutTri = INDEX_NONE;
	return Tree->Bvh.FindNearestHitTriangle(FRay3d(Origin, Dir, true), OutT, OutTri, OutBary, Options) && OutTri != INDEX_NONE;
}

bool FHigh::NearestAlong(const FVector3d& P, const FVector3d& N, double Front, double Rear, double& OutHeight, int32& OutTri, FVector3d& OutBary) const
{
	double Out = 0.0, In = 0.0;
	int32 OutSide = INDEX_NONE, InSide = INDEX_NONE;
	FVector3d OutB, InB;
	const bool bOut = Front > 0.0 && Hit(P, N, Front, Out, OutSide, OutB);
	const bool bIn = Rear > 0.0 && Hit(P, -N, Rear, In, InSide, InB);
	if (!bOut && !bIn) return false;
	const bool bTakeOut = bOut && (!bIn || Out <= In);
	OutHeight = bTakeOut ? Out : -In;
	OutTri = bTakeOut ? OutSide : InSide;
	OutBary = bTakeOut ? OutB : InB;
	return true;
}

FVector3d FHigh::Normal(int32 Tri, const FVector3d& B) const
{
	return (CornerNormals[Tri * 3] * B.X + CornerNormals[Tri * 3 + 1] * B.Y + CornerNormals[Tri * 3 + 2] * B.Z).GetSafeNormal();
}

double FHigh::Curvature(int32 Tri, const FVector3d& B) const
{
	return VertexCurvature[Indices[Tri * 3]] * B.X + VertexCurvature[Indices[Tri * 3 + 1]] * B.Y + VertexCurvature[Indices[Tri * 3 + 2]] * B.Z;
}

FVector3d FHigh::Point(int32 Tri, const FVector3d& B) const
{
	return Positions[Indices[Tri * 3]] * B.X + Positions[Indices[Tri * 3 + 1]] * B.Y + Positions[Indices[Tri * 3 + 2]] * B.Z;
}
} // namespace McpBake
