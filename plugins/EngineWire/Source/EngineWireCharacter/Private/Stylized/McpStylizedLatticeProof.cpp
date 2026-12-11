// Copyright (c) 2025 EngineWire Contributors

#include "Stylized/McpStylized.h"

#include "Animation/MorphTarget.h"
#include "Dom/JsonObject.h"
#include "Engine/SkeletalMesh.h"
#if __has_include("Engine/SkinnedAssetCommon.h") // FSkeletalMeshLODInfo on 5.1+; SkeletalMesh.h includes it only from 5.5
#include "Engine/SkinnedAssetCommon.h"
#endif
#include "Math/RandomStream.h"
#include "Rendering/SkeletalMeshLODModel.h"
#include "Rendering/SkeletalMeshModel.h"

namespace McpStylized
{
// Random lattice poses blended from the built morphs (one weight per control point and axis, the move in spacings)
// against the Bernstein sum of the same poses evaluated straight from the render vertices' rest places, and against
// the basis deltas the build was given less those under its morph threshold (which it drops).
TSharedPtr<FJsonObject> ProveLattice(USkeletalMesh* Mesh, const FLattice& L, int32 Poses, double Reach)
{
	const FSkeletalMeshLODInfo* Info = Mesh->GetLODInfo(0);
	const double Threshold = Info ? Info->BuildSettings.MorphThresholdPosition : 0.0;
	TSharedPtr<FJsonObject> P = MakeShared<FJsonObject>();
	TArray<FSoftSkinVertex> Render;
	if (const FSkeletalMeshModel* Model = Mesh->GetImportedModel(); Model && Model->LODModels.Num()) Model->LODModels[0].GetVertices(Render);
	const TArray<FIntVector> Movable = L.Movable();
	TArray<TMap<int32, FVector3f>> Built;  // per morph: render vertex -> delta
	int32 Missing = 0;
	for (const FIntVector& C : Movable)
	{
		for (int32 Ax = 0; Ax < 3; ++Ax)
		{
			TMap<int32, FVector3f>& M = Built.AddDefaulted_GetRef();
			const UMorphTarget* Morph = Mesh->FindMorphTarget(MorphName(L, C, Ax));
			if (!Morph || !Morph->GetMorphLODModels().Num()) { ++Missing; continue; }
			for (const FMorphTargetDelta& D : Morph->GetMorphLODModels()[0].Vertices) M.Add(int32(D.SourceIdx), D.PositionDelta);
		}
	}
	FRandomStream Random(2028);
	double MaxError = 0.0, MaxMove = 0.0, Leak = 0.0, SeamMove = 0.0, Pipeline = 0.0;
	for (int32 Pose = 0; Pose < Poses; ++Pose)
	{
		TMap<FIntVector, FVector3d> Offset;
		TArray<double> Weight;
		for (const FIntVector& C : Movable)
		{
			FVector3d O = FVector3d::ZeroVector;
			for (int32 Ax = 0; Ax < 3; ++Ax)
			{
				const double W = Random.FRandRange(-Reach, Reach);
				Weight.Add(W);
				O += L.Edge[Ax].GetSafeNormal() * (W * L.Spacing(Ax));
			}
			Offset.Add(C, O);
		}
		for (int32 V = 0; V < Render.Num(); ++V)
		{
			const FVector3d Rest(Render[V].Position);
			FVector3d Blended = Rest;
			for (int32 M = 0; M < Built.Num(); ++M)
			{
				if (const FVector3f* D = Built[M].Find(V)) Blended += Weight[M] * FVector3d(*D);
			}
			const FVector3d S = L.Local(Rest);
			const bool bInside = S.X >= 0.0 && S.X <= 1.0 && S.Y >= 0.0 && S.Y <= 1.0 && S.Z >= 0.0 && S.Z <= 1.0;
			if (!bInside)
			{
				Leak = FMath::Max(Leak, FVector3d::Dist(Blended, Rest));
				continue;
			}
			// A delta within 1% of the threshold may fall either side of it in the build's own float arithmetic: its
			// share is the slack the comparison allows.
			FVector3d Given = Rest;
			double Slack = 0.0;
			for (int32 M = 0; M < Built.Num(); ++M)
			{
				const FIntVector& C = Movable[M / 3];
				const int32 Ax = M % 3;
				const double B = Bernstein(L.Points[0] - 1, C.X, S.X) * Bernstein(L.Points[1] - 1, C.Y, S.Y) * Bernstein(L.Points[2] - 1, C.Z, S.Z);
				const FVector3d D = L.Edge[Ax].GetSafeNormal() * (B * L.Spacing(Ax));
				if (B <= 1e-7) continue;
				if (D.Size() >= Threshold) Given += Weight[M] * D;
				if (FMath::Abs(D.Size() - Threshold) <= 0.01 * Threshold) Slack += FMath::Abs(Weight[M]) * D.Size();
			}
			Pipeline = FMath::Max(Pipeline, FVector3d::Dist(Blended, Given) - Slack);
			const FVector3d Exact = L.Deform(S, [&](const FIntVector& C) { const FVector3d* O = Offset.Find(C); return O ? *O : FVector3d::ZeroVector; });
			MaxError = FMath::Max(MaxError, FVector3d::Dist(Blended, Exact));
			const double Move = FVector3d::Dist(Exact, Rest);
			MaxMove = FMath::Max(MaxMove, Move);
			const double Edge = FMath::Min3(FMath::Min(S.X, 1.0 - S.X), FMath::Min(S.Y, 1.0 - S.Y), FMath::Min(S.Z, 1.0 - S.Z));
			if (L.Frozen > 0 && Edge < 0.02) SeamMove = FMath::Max(SeamMove, Move);
		}
	}
	P->SetNumberField(TEXT("poses"), Poses);
	P->SetNumberField(TEXT("missingMorphs"), Missing);
	P->SetNumberField(TEXT("maxError"), MaxError);
	P->SetNumberField(TEXT("pipelineError"), Pipeline);
	P->SetNumberField(TEXT("buildThreshold"), Threshold);
	P->SetNumberField(TEXT("maxMove"), MaxMove);
	P->SetNumberField(TEXT("outsideMove"), Leak);
	if (L.Frozen > 0) P->SetNumberField(TEXT("seamMove"), SeamMove);
	return P;
}
} // namespace McpStylized
