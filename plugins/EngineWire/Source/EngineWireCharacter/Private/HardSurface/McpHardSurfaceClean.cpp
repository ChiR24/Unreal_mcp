// Copyright (c) 2025 EngineWire Contributors
// Degenerate and sliver triangles collapsed without turning a face over.

#include "HardSurface/McpHardSurface.h"

#include "DynamicMesh/DynamicMesh3.h"

namespace McpHardSurface
{
namespace
{
double HsMinAngle(const FVector3d P[3])
{
	double Smallest = PI;
	for (int32 K = 0; K < 3; ++K)
	{
		const FVector3d E1 = (P[(K + 1) % 3] - P[K]).GetSafeNormal();
		const FVector3d E2 = (P[(K + 2) % 3] - P[K]).GetSafeNormal();
		Smallest = FMath::Min(Smallest, FMath::Acos(FMath::Clamp(E1 | E2, -1.0, 1.0)));
	}
	return Smallest;
}

// Moving RemoveV onto KeepV must not turn any surviving triangle of its ring over.
bool HsCollapseKeepsOrientation(const UE::Geometry::FDynamicMesh3& D, int32 KeepV, int32 RemoveV)
{
	const FVector3d To = D.GetVertex(KeepV);
	for (int32 Tid : D.VtxTrianglesItr(RemoveV))
	{
		const UE::Geometry::FIndex3i Tri = D.GetTriangle(Tid);
		if (Tri.Contains(KeepV)) continue;
		FVector3d Before[3], After[3];
		for (int32 K = 0; K < 3; ++K)
		{
			Before[K] = D.GetVertex(Tri[K]);
			After[K] = Tri[K] == RemoveV ? To : Before[K];
		}
		const FVector3d N0 = (Before[1] - Before[0]) ^ (Before[2] - Before[0]);
		const FVector3d N1 = (After[1] - After[0]) ^ (After[2] - After[0]);
		if ((N0 | N1) <= 0.0) return false;
	}
	return true;
}
} // namespace

double SliverWidthOf(const FProgram& Program, TArrayView<const FInstance> Instances, double Diagonal, double SliverAngleDeg)
{
	double Width = 1e-3 * FMath::Max(Diagonal, 1e-6);
	const double SliverRad = FMath::DegreesToRadians(SliverAngleDeg);
	TSet<const McpSpatial::FMesh*> Seen; // the copies of a part share its mesh
	for (const FInstance& Instance : Instances)
	{
		// A mesh part's needles are what its asset came with, not a shape the program asks for.
		if (!Instance.Local.IsValid() || Program.Parts[Instance.Part].Shape == EShape::Mesh || Seen.Contains(Instance.Local.Get())) continue;
		Seen.Add(Instance.Local.Get());
		const McpSpatial::FMesh& Part = *Instance.Local;
		for (int32 T = 0; T < Part.NumTriangles(); ++T)
		{
			const FVector3d P[3] = {Part.Positions[Part.Indices[3 * T]], Part.Positions[Part.Indices[3 * T + 1]], Part.Positions[Part.Indices[3 * T + 2]]};
			const double Longest = FMath::Sqrt(FMath::Max3(FVector3d::DistSquared(P[0], P[1]), FVector3d::DistSquared(P[1], P[2]), FVector3d::DistSquared(P[2], P[0])));
			const double Across = Longest > 0.0 ? ((P[1] - P[0]) ^ (P[2] - P[0])).Size() / Longest : 0.0;
			// A hair under the strip's own width, which the stored corners round.
			if (Across > 0.0 && 0.99 * Across < Width && HsMinAngle(P) < SliverRad) Width = 0.99 * Across;
		}
	}
	return Width;
}

int32 CleanDegenerates(McpSpatial::FMesh& Mesh, double MinEdge, double MaxMove, double SliverWidth, double SliverAngleDeg)
{
	using namespace UE::Geometry;
	FDynamicMesh3 D;
	D.EnableTriangleGroups();
	for (const FVector3d& P : Mesh.Positions) D.AppendVertex(P);
	for (int32 T = 0; T < Mesh.NumTriangles(); ++T)
	{
		D.AppendTriangle(FIndex3i(Mesh.Indices[3 * T], Mesh.Indices[3 * T + 1], Mesh.Indices[3 * T + 2]), Mesh.TriGroups.IsValidIndex(T) ? Mesh.TriGroups[T] : 0);
	}
	int32 Fixed = 0;
	const double MinEdge2 = MinEdge * MinEdge;
	const double SliverRad = FMath::DegreesToRadians(SliverAngleDeg);
	for (int32 Pass = 0; Pass < 8; ++Pass)
	{
		int32 Changed = 0;
		for (int32 Tid = 0; Tid < D.MaxTriangleID(); ++Tid)
		{
			if (!D.IsTriangle(Tid)) continue;
			const FIndex3i Tri = D.GetTriangle(Tid);
			const FVector3d P[3] = {D.GetVertex(Tri.A), D.GetVertex(Tri.B), D.GetVertex(Tri.C)};
			double Len2[3];
			for (int32 K = 0; K < 3; ++K) Len2[K] = FVector3d::DistSquared(P[K], P[(K + 1) % 3]);
			const int32 Shortest = Len2[0] <= Len2[1] && Len2[0] <= Len2[2] ? 0 : (Len2[1] <= Len2[2] ? 1 : 2);
			const int32 Longest = Len2[0] >= Len2[1] && Len2[0] >= Len2[2] ? 0 : (Len2[1] >= Len2[2] ? 1 : 2);
			const double TwiceArea = ((P[1] - P[0]) ^ (P[2] - P[0])).Size();
			const double Width = Len2[Longest] > 0.0 ? TwiceArea / FMath::Sqrt(Len2[Longest]) : 0.0;
			const bool bDegenerate = Len2[Shortest] < MinEdge2 || TwiceArea < MinEdge * FMath::Sqrt(Len2[Longest]);
			const bool bSliver = !bDegenerate && Width < SliverWidth && HsMinAngle(P) < SliverRad;
			if (!bDegenerate && !bSliver) continue;
			if (Len2[Shortest] < MinEdge2 || (bSliver && Len2[Shortest] < MaxMove * MaxMove))
			{
				// A needle: its two close corners become one (refused where that would pinch the surface or turn a
				// neighbour over). A sliver's corners move at most MaxMove, inside the surface tolerance.
				const int32 A = Tri[Shortest], B = Tri[(Shortest + 1) % 3];
				FDynamicMesh3::FEdgeCollapseInfo Info;
				const bool bKeepA = HsCollapseKeepsOrientation(D, A, B);
				const bool bKeepB = !bKeepA && HsCollapseKeepsOrientation(D, B, A);
				if ((bKeepA || bKeepB || !bSliver) && D.FindEdge(A, B) != IndexConstants::InvalidID
					&& D.CollapseEdge(bKeepB ? B : A, bKeepB ? A : B, Info) == EMeshResult::Ok)
				{
					++Changed;
				}
				continue;
			}
			// A cap: one corner lies (nearly) on the opposite edge; turning that edge makes two sound triangles.
			const int32 Eid = D.FindEdge(Tri[Longest], Tri[(Longest + 1) % 3]);
			if (Eid == IndexConstants::InvalidID || D.IsBoundaryEdge(Eid)) continue;
			if (bSliver)
			{
				// Only where the turn keeps the shape (the apex within MaxMove of the neighbour's plane), keeps
				// material borders, and makes the corner angles better.
				const FIndex2i Pair = D.GetEdgeT(Eid);
				const int32 Other = Pair.A == Tid ? Pair.B : Pair.A;
				if (D.GetTriangleGroup(Other) != D.GetTriangleGroup(Tid)) continue;
				const FIndex2i Opp = D.GetEdgeOpposingV(Eid);
				const int32 Apex = Tri[(Longest + 2) % 3];
				const int32 Far = Opp.A == Apex ? Opp.B : Opp.A;
				const FVector3d E0 = D.GetVertex(Tri[Longest]), E1 = D.GetVertex(Tri[(Longest + 1) % 3]);
				const FVector3d Q = D.GetVertex(Far), X = D.GetVertex(Apex);
				const FVector3d N = ((E1 - E0) ^ (Q - E0)).GetSafeNormal();
				if (N.IsNearlyZero() || FMath::Abs((X - E0) | N) > MaxMove) continue;
				const FVector3d T1[3] = {X, E0, Q}, T2[3] = {X, Q, E1}, Old2[3] = {E0, E1, Q};
				if (FMath::Min(HsMinAngle(T1), HsMinAngle(T2)) <= FMath::Min(HsMinAngle(P), HsMinAngle(Old2))) continue;
			}
			FDynamicMesh3::FEdgeFlipInfo Info;
			if (D.FlipEdge(Eid, Info) == EMeshResult::Ok) ++Changed;
		}
		Fixed += Changed;
		if (Changed == 0) break;
	}
	if (Fixed == 0) return 0;
	McpSpatial::FMesh Out;
	TMap<int32, int32> Remap;
	for (int32 Tid : D.TriangleIndicesItr())
	{
		const FIndex3i Tri = D.GetTriangle(Tid);
		for (int32 K = 0; K < 3; ++K)
		{
			int32* Known = Remap.Find(Tri[K]);
			Out.Indices.Add(Known ? *Known : Remap.Add(Tri[K], Out.Positions.Add(D.GetVertex(Tri[K]))));
		}
		Out.TriGroups.Add(D.GetTriangleGroup(Tid));
	}
	FillCornerProps(Out);
	Mesh = MoveTemp(Out);
	return Fixed;
}
} // namespace McpHardSurface
