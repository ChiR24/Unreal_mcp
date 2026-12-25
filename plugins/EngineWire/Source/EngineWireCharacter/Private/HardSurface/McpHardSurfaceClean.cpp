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

FVector3d HsAreaNormal(const UE::Geometry::FDynamicMesh3& D, const UE::Geometry::FIndex3i& Tri)
{
	const FVector3d A = D.GetVertex(Tri.A);
	return (D.GetVertex(Tri.B) - A) ^ (D.GetVertex(Tri.C) - A);
}

// Whether one of the triangles a change makes, in place of the ones that are gone, lies face to face with the next one over an
// edge. Each turn may be small: a strip between two walls a hair apart, turned into one of them, lay on the other as a fin.
bool HsFolds(const UE::Geometry::FDynamicMesh3& D, TArrayView<const UE::Geometry::FIndex3i> Made, TFunctionRef<bool(int32)> IsGone)
{
	const auto Opposed = [](const FVector3d& N, const FVector3d& M) { return (N | M) < -0.99 * N.Size() * M.Size(); };
	TMap<TPair<int32, int32>, FVector3d> Sides; // by the edge as the triangle runs along it
	for (const UE::Geometry::FIndex3i& Tri : Made)
	{
		for (int32 K = 0; K < 3; ++K) Sides.Add({Tri[K], Tri[(K + 1) % 3]}, HsAreaNormal(D, Tri));
	}
	for (const TPair<TPair<int32, int32>, FVector3d>& Side : Sides)
	{
		if (const FVector3d* Next = Sides.Find({Side.Key.Value, Side.Key.Key}))
		{
			if (Opposed(Side.Value, *Next)) return true;
			continue;
		}
		const int32 Eid = D.FindEdge(Side.Key.Key, Side.Key.Value);
		if (Eid == IndexConstants::InvalidID) continue;
		const UE::Geometry::FIndex2i Pair = D.GetEdgeT(Eid);
		for (const int32 Tid : {Pair.A, Pair.B})
		{
			if (Tid != IndexConstants::InvalidID && !IsGone(Tid) && Opposed(Side.Value, HsAreaNormal(D, D.GetTriangle(Tid)))) return true;
		}
	}
	return false;
}

// What moving RemoveV onto KeepV does to the triangles around it: 0 where one is turned over, 1 where one folds onto the next, 2
// where all is well.
int32 HsCollapseGrade(const UE::Geometry::FDynamicMesh3& D, int32 KeepV, int32 RemoveV)
{
	TArray<UE::Geometry::FIndex3i, TInlineAllocator<16>> Made;
	for (int32 Tid : D.VtxTrianglesItr(RemoveV))
	{
		const UE::Geometry::FIndex3i Tri = D.GetTriangle(Tid);
		if (Tri.Contains(KeepV)) continue;
		UE::Geometry::FIndex3i& Moved = Made.Add_GetRef(Tri);
		Moved[Tri.IndexOf(RemoveV)] = KeepV;
		if ((HsAreaNormal(D, Tri) | HsAreaNormal(D, Moved)) <= 0.0) return 0;
	}
	return HsFolds(D, Made, [&D, RemoveV](int32 Tid) { return D.GetTriangle(Tid).Contains(RemoveV); }) ? 1 : 2;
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
				// A needle: its two close corners become one, the one that does its neighbours less harm (refused where that would
				// pinch the surface). A sliver's corners move at most MaxMove, inside the surface tolerance, and only where it
				// does none.
				const int32 A = Tri[Shortest], B = Tri[(Shortest + 1) % 3];
				FDynamicMesh3::FEdgeCollapseInfo Info;
				const int32 GradeA = HsCollapseGrade(D, A, B), GradeB = GradeA == 2 ? 0 : HsCollapseGrade(D, B, A);
				if ((!bSliver || FMath::Max(GradeA, GradeB) == 2) && D.FindEdge(A, B) != IndexConstants::InvalidID
					&& D.CollapseEdge(GradeB > GradeA ? B : A, GradeB > GradeA ? A : B, Info) == EMeshResult::Ok)
				{
					++Changed;
				}
				continue;
			}
			// A cap: one corner lies (nearly) on the opposite edge; turning that edge makes two sound triangles. Not where the
			// neighbour's far corner lies past an end of that edge: one of the two would lie turned over on the other.
			const int32 Eid = D.FindEdge(Tri[Longest], Tri[(Longest + 1) % 3]);
			if (Eid == IndexConstants::InvalidID || D.IsBoundaryEdge(Eid)) continue;
			const FIndex2i Pair = D.GetEdgeT(Eid), Opp = D.GetEdgeOpposingV(Eid);
			const int32 Apex = Tri[(Longest + 2) % 3], Far = Opp.A == Apex ? Opp.B : Opp.A;
			const FVector3d E0 = D.GetVertex(Tri[Longest]), E1 = D.GetVertex(Tri[(Longest + 1) % 3]);
			const FVector3d Q = D.GetVertex(Far), X = D.GetVertex(Apex);
			const FVector3d Side = HsAreaNormal(D, D.GetTriangle(Pair.A == Tid ? Pair.B : Pair.A));
			const FIndex3i Turned[2] = {FIndex3i(Apex, Tri[Longest], Far), FIndex3i(Apex, Far, Tri[(Longest + 1) % 3])};
			if ((HsAreaNormal(D, Turned[0]) | Side) < 0.0 || (HsAreaNormal(D, Turned[1]) | Side) < 0.0
				|| HsFolds(D, Turned, [&Pair](int32 At) { return At == Pair.A || At == Pair.B; })) continue;
			if (bSliver)
			{
				// Only where the turn keeps the shape (the apex within MaxMove of the neighbour's plane), keeps
				// material borders, and makes the corner angles better.
				if (D.GetTriangleGroup(Pair.A) != D.GetTriangleGroup(Pair.B)) continue;
				const FVector3d N = Side.GetSafeNormal();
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
