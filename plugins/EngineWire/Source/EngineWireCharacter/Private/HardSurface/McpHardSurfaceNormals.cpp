// Copyright (c) 2025 EngineWire Contributors
// Corner normals split at hard edges, and box-projected UVs.

#include "HardSurface/McpHardSurfaceBuilder.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

namespace McpHardSurface
{
namespace
{
// Union-find over triangle corners.
struct FHsCorners
{
	TArray<int32> Parent;
	explicit FHsCorners(int32 N)
	{
		Parent.SetNum(N);
		for (int32 I = 0; I < N; ++I) Parent[I] = I;
	}
	int32 Find(int32 X)
	{
		while (Parent[X] != X) X = Parent[X] = Parent[Parent[X]];
		return X;
	}
	void Join(int32 A, int32 B) { Parent[Find(A)] = Find(B); }
};
} // namespace

void HardEdgeWedges(const McpSpatial::FMesh& Mesh, double HardAngleDeg, TArray<int32>& OutWedge, TArray<FVector3d>& OutFaceNormal, TArray<int32>& OutWeldId)
{
	const int32 NT = Mesh.NumTriangles();
	FHsBuilder Weld;
	OutWeldId.SetNum(Mesh.Positions.Num());
	for (int32 V = 0; V < Mesh.Positions.Num(); ++V) OutWeldId[V] = Weld.Vertex(Mesh.Positions[V]);
	OutFaceNormal.SetNum(NT);
	for (int32 T = 0; T < NT; ++T)
	{
		const FVector3d& A = Mesh.Positions[Mesh.Indices[3 * T]];
		const FVector3d& B = Mesh.Positions[Mesh.Indices[3 * T + 1]];
		const FVector3d& C = Mesh.Positions[Mesh.Indices[3 * T + 2]];
		const double Longest2 = FMath::Max3(FVector3d::DistSquared(A, B), FVector3d::DistSquared(B, C), FVector3d::DistSquared(C, A));
		const FVector3d Cross = (B - A) ^ (C - A);
		// A triangle with next to no area for its length has no trustworthy direction: it joins no wedge (zero normal). A small
		// one has: GetSafeNormal calls every face under a tenth of a millimetre across zero, and those were shaded straight up.
		const double Size = Cross.Size();
		OutFaceNormal[T] = Size <= 1e-6 * Longest2 ? FVector3d::ZeroVector : Cross / Size;
	}
	// Each welded edge with the corners of each face at its two ends.
	TMap<TPair<int32, int32>, TArray<TPair<int32, int32>>> EdgeCorners; // (lo, hi) -> [(corner at lo, corner at hi)]
	for (int32 T = 0; T < NT; ++T)
	{
		for (int32 K = 0; K < 3; ++K)
		{
			const int32 CA = 3 * T + K, CB = 3 * T + (K + 1) % 3;
			const int32 A = OutWeldId[Mesh.Indices[CA]], B = OutWeldId[Mesh.Indices[CB]];
			if (A == B) continue;
			EdgeCorners.FindOrAdd(A < B ? TPair<int32, int32>(A, B) : TPair<int32, int32>(B, A)).Add(A < B ? TPair<int32, int32>(CA, CB) : TPair<int32, int32>(CB, CA));
		}
	}
	const double CosHard = FMath::Cos(FMath::DegreesToRadians(HardAngleDeg + HardEdgeMarginDeg));
	FHsCorners Sets(3 * NT);
	for (const TPair<TPair<int32, int32>, TArray<TPair<int32, int32>>>& Edge : EdgeCorners)
	{
		if (Edge.Value.Num() != 2) continue; // an open or non-manifold edge never smooths across
		const int32 T0 = Edge.Value[0].Key / 3, T1 = Edge.Value[1].Key / 3;
		if (OutFaceNormal[T0].IsNearlyZero() || OutFaceNormal[T1].IsNearlyZero() || (OutFaceNormal[T0] | OutFaceNormal[T1]) < CosHard) continue;
		Sets.Join(Edge.Value[0].Key, Edge.Value[1].Key);
		Sets.Join(Edge.Value[0].Value, Edge.Value[1].Value);
	}
	OutWedge.SetNum(3 * NT);
	for (int32 C = 0; C < 3 * NT; ++C) OutWedge[C] = Sets.Find(C);
}

TMap<int32, FVector3d> WedgeNormals(const McpSpatial::FMesh& Mesh, const TArray<int32>& Wedge, const TArray<FVector3d>& FaceNormal)
{
	// Weighted by the angle each face spans at the vertex (Thurmer and Wuthrich).
	// FindOrAdd starts a sum at zero explicitly: a default FVector3d holds no set value before UE 5.2.
	TMap<int32, FVector3d> Sum;
	for (int32 C = 0; C < Wedge.Num(); ++C)
	{
		const int32 T = C / 3, K = C % 3;
		const FVector3d& P = Mesh.Positions[Mesh.Indices[C]];
		const FVector3d E1 = (Mesh.Positions[Mesh.Indices[3 * T + (K + 1) % 3]] - P).GetSafeNormal();
		const FVector3d E2 = (Mesh.Positions[Mesh.Indices[3 * T + (K + 2) % 3]] - P).GetSafeNormal();
		const double Angle = FMath::Acos(FMath::Clamp(E1 | E2, -1.0, 1.0));
		Sum.FindOrAdd(Wedge[C], FVector3d::ZeroVector) += FaceNormal[T] * Angle;
	}
	return Sum;
}

void SplitHardNormals(McpSpatial::FMesh& Mesh, double HardAngleDeg)
{
	if (Mesh.NumCornerProps < 3) return;
	TArray<int32> Wedge, WeldId;
	TArray<FVector3d> FaceNormal;
	HardEdgeWedges(Mesh, HardAngleDeg, Wedge, FaceNormal, WeldId);
	const TMap<int32, FVector3d> Sum = WedgeNormals(Mesh, Wedge, FaceNormal);
	for (int32 C = 0; C < Wedge.Num(); ++C)
	{
		const FVector3d* S = Sum.Find(Wedge[C]);
		FVector3d N = (S && !S->IsNearlyZero()) ? S->GetSafeNormal() : FaceNormal[C / 3];
		if (N.IsNearlyZero())
		{
			// A flat triangle: its own (unstable) cross product, which draws nothing at that size.
			const int32 T = C / 3;
			const FVector3d& A = Mesh.Positions[Mesh.Indices[3 * T]];
			N = ((Mesh.Positions[Mesh.Indices[3 * T + 1]] - A) ^ (Mesh.Positions[Mesh.Indices[3 * T + 2]] - A)).GetSafeNormal(UE_DOUBLE_SMALL_NUMBER, FVector3d::UnitZ());
		}
		double* Prop = &Mesh.CornerProps[C * Mesh.NumCornerProps + FMath::Max(0, Mesh.NormalProp)];
		Prop[0] = N.X;
		Prop[1] = N.Y;
		Prop[2] = N.Z;
	}
}

void BoxProjectUvs(McpSpatial::FMesh& Mesh, double UvScale)
{
	if (Mesh.NumCornerProps < 9) return;
	const double Scale = UvScale > 0.0 ? 1.0 / UvScale : 0.01;
	for (int32 T = 0; T < Mesh.NumTriangles(); ++T)
	{
		const FVector3d& A = Mesh.Positions[Mesh.Indices[3 * T]];
		const FVector3d N = (Mesh.Positions[Mesh.Indices[3 * T + 1]] - A) ^ (Mesh.Positions[Mesh.Indices[3 * T + 2]] - A);
		const FVector3d Abs(FMath::Abs(N.X), FMath::Abs(N.Y), FMath::Abs(N.Z));
		const int32 Dom = Abs.X >= Abs.Y && Abs.X >= Abs.Z ? 0 : (Abs.Y >= Abs.Z ? 1 : 2);
		const int32 U = (Dom + 1) % 3, W = (Dom + 2) % 3;
		const double Flip = N[Dom] >= 0.0 ? 1.0 : -1.0;
		for (int32 K = 0; K < 3; ++K)
		{
			const FVector3d& P = Mesh.Positions[Mesh.Indices[3 * T + K]];
			double* Prop = &Mesh.CornerProps[(3 * T + K) * Mesh.NumCornerProps + 7];
			Prop[0] = Flip * P[U] * Scale;
			Prop[1] = -P[W] * Scale;
		}
	}
}
} // namespace McpHardSurface
