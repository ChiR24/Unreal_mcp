// Copyright (c) 2025 EngineWire Contributors
// audit_hard_surface's checks of the mesh alone: hard edges and outward normals, slivers, wall thickness.

#include "HardSurface/McpHardSurfaceAuditChecks.h"

#include "Dom/JsonObject.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAABBTree3.h"
#include "Foundation/BridgeHelpers/Responses/McpRuleJudge.h"
#include "Foundation/Solvers/McpUnionFind.h"
#include "Algo/BinarySearch.h"
#include "Async/ParallelFor.h"
#include "Math/RandomStream.h"
#include "Dom/JsonValue.h"

namespace McpHardSurface
{
FString AuditAt(const FVector3d& P) { return FString::Printf(TEXT("(%.2f, %.2f, %.2f)"), P.X, P.Y, P.Z); }

TArray<TSharedPtr<FJsonValue>> AuditVec(const FVector3d& P)
{
	return {MakeShared<FJsonValueNumber>(FMath::RoundToDouble(P.X * 1000.0) / 1000.0), MakeShared<FJsonValueNumber>(FMath::RoundToDouble(P.Y * 1000.0) / 1000.0),
		MakeShared<FJsonValueNumber>(FMath::RoundToDouble(P.Z * 1000.0) / 1000.0)};
}

FVector3d HsCornerNormal(const McpSpatial::FMesh& Mesh, int32 Corner)
{
	const double* P = &Mesh.CornerProps[Corner * Mesh.NumCornerProps + FMath::Max(0, Mesh.NormalProp)];
	return FVector3d(P[0], P[1], P[2]).GetSafeNormal();
}

void AuditHardEdges(const McpSpatial::FMesh& Mesh, const FAuditOptions& Options, FMcpRuleJudge& Judge, const TSharedPtr<FJsonObject>& Out, TArray<int32>& OutFaces)
{
	TArray<int32> Wedge, WeldId;
	TArray<FVector3d> FaceNormal;
	HardEdgeWedges(Mesh, Options.HardAngleDeg, Wedge, FaceNormal, WeldId);
	const double CosSame = FMath::Cos(FMath::DegreesToRadians(1.0)), CosAlike = FMath::Cos(FMath::DegreesToRadians(2.0));
	TMap<int32, FVector3d> Own; // each wedge's normal as it should be, made once two look the same across a hard edge
	int32 Smoothed = 0, Split = 0, Inward = 0, Checked = 0;
	// A triangle with next to no area has no direction to judge its normals by (the slivers rule counts it). Any other may
	// have turned a little since its normals were made: an asset keeps its corners as floats, and a narrow face along a seam
	// turns by whole degrees on that rounding; one no higher than the rounding may lie turned over.
	TArray<bool> Flat;
	Flat.SetNum(Mesh.NumTriangles());
	TArray<double> TurnedDeg;
	TurnedDeg.SetNum(Mesh.NumTriangles());
	double Reach = 0.0;
	for (const FVector3d& P : Mesh.Positions) Reach = FMath::Max(Reach, P.GetAbsMax());
	for (int32 T = 0; T < Mesh.NumTriangles(); ++T)
	{
		const FVector3d& A = Mesh.Positions[Mesh.Indices[3 * T]];
		const FVector3d& B = Mesh.Positions[Mesh.Indices[3 * T + 1]];
		const FVector3d& C = Mesh.Positions[Mesh.Indices[3 * T + 2]];
		const double Longest2 = FMath::Max3(FVector3d::DistSquared(A, B), FVector3d::DistSquared(B, C), FVector3d::DistSquared(C, A));
		const double TwiceArea = ((B - A) ^ (C - A)).Size();
		Flat[T] = TwiceArea <= 1e-6 * Longest2;
		const double Rounding = Flat[T] ? 1.0 : 2.0 * FLT_EPSILON * Reach * FMath::Sqrt(Longest2) / TwiceArea; // of its height
		TurnedDeg[T] = Rounding >= 1.0 ? 180.0 : FMath::RadiansToDegrees(FMath::Asin(Rounding));
		OutFaces.Add(T);
	}
	TMap<TPair<int32, int32>, TArray<TPair<int32, int32>>> EdgeCorners;
	for (int32 T = 0; T < Mesh.NumTriangles(); ++T)
	{
		for (int32 K = 0; K < 3; ++K)
		{
			const int32 CA = 3 * T + K, CB = 3 * T + (K + 1) % 3;
			const int32 A = WeldId[Mesh.Indices[CA]], B = WeldId[Mesh.Indices[CB]];
			if (A != B) EdgeCorners.FindOrAdd(A < B ? TPair<int32, int32>(A, B) : TPair<int32, int32>(B, A)).Add(A < B ? TPair<int32, int32>(CA, CB) : TPair<int32, int32>(CB, CA));
			const double AwayDeg = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(HsCornerNormal(Mesh, CA) | FaceNormal[T], -1.0, 1.0)));
			if (AwayDeg - TurnedDeg[T] >= 89.99 && Inward++ < 4) // a corner with no normal at all reads as 90 degrees away
			{
				Judge(TEXT("normals_outward"), false, FString::Printf(TEXT("a corner normal at %s points into the solid"), *AuditAt(Mesh.Positions[Mesh.Indices[CA]])));
			}
		}
	}
	Judge(TEXT("normals_outward"), Inward == 0, FString::Printf(TEXT("%d corner normals point into the solid"), Inward));
	const double BorderDeg = Options.HardAngleDeg + HardEdgeMarginDeg;
	for (const TPair<TPair<int32, int32>, TArray<TPair<int32, int32>>>& Edge : EdgeCorners)
	{
		if (Edge.Value.Num() != 2) continue;
		const int32 T0 = Edge.Value[0].Key / 3, T1 = Edge.Value[1].Key / 3;
		const bool bSameAt[2] = {(HsCornerNormal(Mesh, Edge.Value[0].Key) | HsCornerNormal(Mesh, Edge.Value[1].Key)) >= CosSame,
			(HsCornerNormal(Mesh, Edge.Value[0].Value) | HsCornerNormal(Mesh, Edge.Value[1].Value)) >= CosSame};
		if (bSameAt[0] && bSameAt[1]) OutFaces[McpUnionFindRoot(OutFaces, T0)] = McpUnionFindRoot(OutFaces, T1);
		if (Flat[T0] || Flat[T1]) continue;
		const double TurnDeg = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(FaceNormal[T0] | FaceNormal[T1], -1.0, 1.0)));
		if (FMath::Abs(TurnDeg - BorderDeg) <= TurnedDeg[T0] + TurnedDeg[T1]) continue; // rounding may have taken it across
		const bool bHard = TurnDeg > BorderDeg;
		for (int32 End = 0; End < 2; ++End)
		{
			const int32 C0 = End == 0 ? Edge.Value[0].Key : Edge.Value[0].Value;
			const int32 C1 = End == 0 ? Edge.Value[1].Key : Edge.Value[1].Value;
			++Checked;
			if (!bHard && !bSameAt[End])
			{
				if (Split++ < 4) Judge(TEXT("hard_edges"), false, FString::Printf(TEXT("normals split across a gentle edge at %s (a visible facet)"), *AuditAt(Mesh.Positions[Mesh.Indices[C0]])));
			}
			else if (bHard && Wedge[C0] != Wedge[C1] && bSameAt[End])
			{
				// The faces on either side can lean alike on average, where a crease runs out among rounded faces: the two then
				// have one normal and are right to.
				if (Own.Num() == 0) Own = WedgeNormals(Mesh, Wedge, FaceNormal);
				if ((Own[Wedge[C0]].GetSafeNormal() | Own[Wedge[C1]].GetSafeNormal()) >= CosAlike) continue;
				if (Smoothed++ < 4) Judge(TEXT("hard_edges"), false, FString::Printf(TEXT("normals smoothed across a hard edge at %s (it shades as a blur)"), *AuditAt(Mesh.Positions[Mesh.Indices[C0]])));
			}
		}
	}
	Judge(TEXT("hard_edges"), Smoothed == 0 && Split == 0, FString::Printf(TEXT("%d hard edge ends smoothed, %d gentle edge ends split"), Smoothed, Split));
	Out->SetNumberField(TEXT("hardEdgeEndsChecked"), Checked);
}

// A long strip of a tessellated curve (a cylinder's wall) is a needle by angle but centimetres wide, and draws right. So does
// a thin triangle in a wide face: a flat plate with round holes is cut into many, and none can be seen. What shows is a face
// that is thin as a whole, the hairline a boolean leaves along a seam.
void AuditSlivers(const McpSpatial::FMesh& Mesh, double Thin, TArray<int32>& Faces, const FAuditOptions& Options, FMcpRuleJudge& Judge, const TSharedPtr<FJsonObject>& Out)
{
	struct FFace
	{
		double Area = 0.0;
		FBox3d Box = FBox3d(ForceInit);
	};
	TMap<int32, FFace> Whole;
	TArray<int32> Narrow;
	int32 Slivers = 0, Needles = 0;
	const double MinRad = FMath::DegreesToRadians(Options.MinAngleDeg);
	for (int32 T = 0; T < Mesh.NumTriangles(); ++T)
	{
		double Smallest = PI, Longest2 = 0.0;
		FFace& Face = Whole.FindOrAdd(McpUnionFindRoot(Faces, T));
		for (int32 K = 0; K < 3; ++K)
		{
			const FVector3d& P = Mesh.Positions[Mesh.Indices[3 * T + K]];
			Face.Box += P;
			const FVector3d& Q = Mesh.Positions[Mesh.Indices[3 * T + (K + 1) % 3]];
			Longest2 = FMath::Max(Longest2, FVector3d::DistSquared(P, Q));
			const FVector3d E1 = (Q - P).GetSafeNormal();
			const FVector3d E2 = (Mesh.Positions[Mesh.Indices[3 * T + (K + 2) % 3]] - P).GetSafeNormal();
			Smallest = FMath::Min(Smallest, FMath::Acos(FMath::Clamp(E1 | E2, -1.0, 1.0)));
		}
		const FVector3d& A = Mesh.Positions[Mesh.Indices[3 * T]];
		const double TwiceArea = ((Mesh.Positions[Mesh.Indices[3 * T + 1]] - A) ^ (Mesh.Positions[Mesh.Indices[3 * T + 2]] - A)).Size();
		Face.Area += 0.5 * TwiceArea;
		if (Smallest >= MinRad) continue;
		++Needles;
		if (Longest2 > 0.0 && TwiceArea / FMath::Sqrt(Longest2) < Thin) Narrow.Add(T);
	}
	for (const int32 T : Narrow)
	{
		const FFace& Face = Whole[McpUnionFindRoot(Faces, T)];
		const double Length = Face.Box.GetSize().Size();
		Slivers += Face.Area < Length * FMath::Min(Thin, Length * FMath::Tan(MinRad));
	}
	const double Share = Mesh.NumTriangles() ? double(Slivers) / Mesh.NumTriangles() : 0.0;
	Judge(TEXT("slivers"), Share <= Options.MaxSliverShare, FString::Printf(TEXT("%.1f%% of triangles are slivers of hairline faces: under %.2f degrees and under %.4f cm across (allowed %.1f%%)"),
		100.0 * Share, Options.MinAngleDeg, Thin, 100.0 * Options.MaxSliverShare));
	Out->SetNumberField(TEXT("sliverShare"), Share);
	Out->SetNumberField(TEXT("needles"), Needles);
}

bool AuditThickness(const McpSpatial::FMesh& Mesh, const TArray<FVector3d>& Points, const TArray<FVector3d>& Normals, double Diagonal, const FAuditOptions& Options,
	FMcpRuleJudge& Judge, const TSharedPtr<FJsonObject>& Out, const std::atomic<bool>* Stop)
{
	auto Stopped = [Stop]() { return Stop && Stop->load(std::memory_order_relaxed); };
	UE::Geometry::FDynamicMesh3 Dyn;
	for (const FVector3d& P : Mesh.Positions) Dyn.AppendVertex(P);
	for (int32 T = 0; T < Mesh.NumTriangles(); ++T) Dyn.AppendTriangle(Mesh.Indices[3 * T], Mesh.Indices[3 * T + 1], Mesh.Indices[3 * T + 2]);
	if (Stopped()) return false;
	UE::Geometry::FDynamicMeshAABBTree3 Tree(&Dyn);
	double Thinnest = TNumericLimits<double>::Max();
	FVector3d ThinAt = FVector3d::ZeroVector;
	int32 Thin = 0;
	const double Eps = 1e-4 * FMath::Max(Diagonal, 1.0);
	for (int32 I = 0; I < Points.Num(); ++I)
	{
		if ((I & 255) == 0 && Stopped()) return false;
		const FRay3d Ray(Points[I] - Normals[I] * Eps, -Normals[I]);
		double Hit = TNumericLimits<double>::Max();
		int32 HitTri = INDEX_NONE;
		if (!Tree.FindNearestHitTriangle(Ray, Hit, HitTri)) continue;
		const double Depth = Hit + Eps;
		if (Depth < Thinnest)
		{
			Thinnest = Depth;
			ThinAt = Points[I];
		}
		if (Depth < Options.MinThickness && Thin++ < 4)
		{
			Judge(TEXT("thickness"), false, FString::Printf(TEXT("the wall at %s is %.3f cm thick (at least %.3f asked)"), *AuditAt(Points[I]), Depth, Options.MinThickness));
		}
	}
	Judge(TEXT("thickness"), Thin == 0, FString::Printf(TEXT("%d of %d samples are thinner than %.3f cm"), Thin, Points.Num(), Options.MinThickness));
	if (Thinnest < TNumericLimits<double>::Max())
	{
		Out->SetNumberField(TEXT("thinnest"), Thinnest);
		Out->SetArrayField(TEXT("thinnestAt"), AuditVec(ThinAt));
	}
	return true;
}
} // namespace McpHardSurface
