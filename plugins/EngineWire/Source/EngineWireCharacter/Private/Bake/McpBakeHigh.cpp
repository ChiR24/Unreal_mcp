// Copyright (c) 2025 EngineWire Contributors

#include "Bake/McpBakeRequest.h"

#include "IndexTypes.h"
#include "Spatial/MeshAABBTree3.h"

#include <algorithm>

namespace McpBake
{
namespace
{
// Some of the high mesh's triangles (Tris, positions in its triangle list) as a mesh of their own, for the engine's BVH
// over just those: what the engine's index-array adapter answers, for a part.
struct FPartMesh
{
	const TArray<FVector3d>* SourceVertices = nullptr;
	const TArray<int32>* SourceIndices = nullptr;
	const int32* Tris = nullptr;
	int32 Count = 0;
	bool IsTriangle(int32 T) const { return T >= 0 && T < Count; }
	bool IsVertex(int32 V) const { return SourceVertices->IsValidIndex(V); }
	int32 MaxTriangleID() const { return Count; }
	int32 MaxVertexID() const { return SourceVertices->Num(); }
	int32 TriangleCount() const { return Count; }
	int32 VertexCount() const { return SourceVertices->Num(); }
	uint64 GetChangeStamp() const { return 1; }
	UE::Geometry::FIndex3i GetTriangle(int32 T) const
	{
		const int32* C = &(*SourceIndices)[Tris[T] * 3];
		return UE::Geometry::FIndex3i(C[0], C[1], C[2]);
	}
	FVector3d GetVertex(int32 V) const { return (*SourceVertices)[V]; }
	void GetTriVertices(int32 T, FVector3d& V0, FVector3d& V1, FVector3d& V2) const
	{
		const UE::Geometry::FIndex3i C = GetTriangle(T);
		V0 = (*SourceVertices)[C.A];
		V1 = (*SourceVertices)[C.B];
		V2 = (*SourceVertices)[C.C];
	}
};

// Whether the segment Origin + t Dir, t in [0, MaxT], meets Box.
bool Meets(const FBox3d& Box, const FVector3d& Origin, const FVector3d& Dir, double MaxT)
{
	double Near = 0.0, Far = MaxT;
	for (int32 A = 0; A < 3; ++A)
	{
		if (FMath::Abs(Dir[A]) < 1e-300)
		{
			if (Origin[A] < Box.Min[A] || Origin[A] > Box.Max[A]) return false;
			continue;
		}
		const double T0 = (Box.Min[A] - Origin[A]) / Dir[A], T1 = (Box.Max[A] - Origin[A]) / Dir[A];
		Near = FMath::Max(Near, FMath::Min(T0, T1));
		Far = FMath::Min(Far, FMath::Max(T0, T1));
		if (Near > Far) return false;
	}
	return true;
}
} // namespace

// The triangles in parts of at most PartTriangles, split at the median of their centres along the longest axis, each
// part with its box (a little wide, so a ray grazing it is not missed) and the engine's BVH over it.
struct FHigh::FTree
{
	struct FPart
	{
		FPartMesh Mesh;
		FBox3d Box;
		UE::Geometry::TMeshAABBTree3<FPartMesh> Bvh;
	};
	TArray<int32> Order;
	TArray<TUniquePtr<FPart>> Parts;
};

FHigh::FHigh(const McpSpatial::FMesh& Mesh, const std::atomic<bool>* Stop, TFunction<void(int32 Built, int32 Parts)> OnPart, int32 PartTriangles)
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
	// The engine builds a BVH to its end once begun: it is built a part at a time, each split and part checked, so a
	// stop waits for one part's build at most.
	TUniquePtr<FTree> Built = MakeUnique<FTree>();
	const int32 Triangles = Indices.Num() / 3;
	TArray<FVector3d> Centres;
	Centres.SetNumUninitialized(Triangles);
	Built->Order.SetNumUninitialized(Triangles);
	for (int32 T = 0; T < Triangles; ++T)
	{
		if (Stopped(T)) return;
		Centres[T] = (Positions[Indices[T * 3]] + Positions[Indices[T * 3 + 1]] + Positions[Indices[T * 3 + 2]]) / 3.0;
		Built->Order[T] = T;
	}
	TArray<TPair<int32, int32>> Split = {{0, Triangles}}, Ranges;
	while (Split.Num() > 0)
	{
		if (Stop && Stop->load(std::memory_order_relaxed)) return;
		const TPair<int32, int32> Range = Split.Pop();
		if (Range.Value <= FMath::Max(1, PartTriangles))
		{
			if (Range.Value > 0) Ranges.Add(Range);
			continue;
		}
		FBox3d Spread(ForceInit);
		for (int32 I = Range.Key; I < Range.Key + Range.Value; ++I) Spread += Centres[Built->Order[I]];
		const FVector3d Size = Spread.GetSize();
		const int32 Axis = Size.X >= Size.Y && Size.X >= Size.Z ? 0 : Size.Y >= Size.Z ? 1 : 2;
		int32* const First = Built->Order.GetData() + Range.Key;
		const int32 Half = Range.Value / 2;
		std::nth_element(First, First + Half, First + Range.Value, [&Centres, Axis](int32 A, int32 B) { return Centres[A][Axis] < Centres[B][Axis]; });
		Split.Add({Range.Key + Half, Range.Value - Half});
		Split.Add({Range.Key, Half});
	}
	Centres.Empty();
	const double Wide = 1e-9 * (1.0 + Bounds.GetSize().GetMax());
	for (const TPair<int32, int32>& Range : Ranges)
	{
		TUniquePtr<FTree::FPart> Part = MakeUnique<FTree::FPart>();
		Part->Mesh = {&Positions, &Indices, Built->Order.GetData() + Range.Key, Range.Value};
		Part->Box = FBox3d(ForceInit);
		for (int32 C = Range.Key * 3; C < (Range.Key + Range.Value) * 3; ++C) Part->Box += Positions[Indices[Built->Order[C / 3] * 3 + C % 3]];
		Part->Box = Part->Box.ExpandBy(Wide);
		Part->Bvh.SetMesh(&Part->Mesh, true);
		Built->Parts.Add(MoveTemp(Part));
		if (OnPart) OnPart(Built->Parts.Num(), Ranges.Num());
		if (Stop && Stop->load(std::memory_order_relaxed)) return;
	}
	Tree = MoveTemp(Built);
}

FHigh::~FHigh() = default;

bool FHigh::Hit(const FVector3d& Origin, const FVector3d& Dir, double MaxT, double& OutT, int32& OutTri, FVector3d& OutBary) const
{
	// The nearest hit over the parts the segment meets, each asked only for one nearer than the best so far.
	UE::Geometry::IMeshSpatial::FQueryOptions Options;
	Options.MaxDistance = MaxT;
	OutTri = INDEX_NONE;
	const FRay3d Ray(Origin, Dir, true);
	for (const TUniquePtr<FTree::FPart>& Part : Tree->Parts)
	{
		double T = 0.0;
		int32 Tri = INDEX_NONE;
		FVector3d Bary;
		if (!Meets(Part->Box, Origin, Dir, Options.MaxDistance) || !Part->Bvh.FindNearestHitTriangle(Ray, T, Tri, Bary, Options) || Tri == INDEX_NONE) continue;
		OutT = T;
		OutTri = Part->Mesh.Tris[Tri];
		OutBary = Bary;
		Options.MaxDistance = T;
	}
	return OutTri != INDEX_NONE;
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
