// Copyright (c) 2025 EngineWire Contributors

#include "Rig/McpAutoRigSweep.h"

#include "Async/ParallelFor.h"
#include "Dom/JsonValue.h"
#include "McpCharJson.h"

namespace McpAutoRig
{
FSweepRest ReadSweepRest(const FSurface& Surface, const FSkeleton& Skeleton, const TArray<TArray<FInfluence>>& Weights, bool bSelfIntersections, const std::atomic<bool>* Stop)
{
	const int32 NB = Skeleton.Bones.Num();
	const int32 NT = Surface.Triangles.Num() / 3;
	FSweepRest Out;
	// Each triangle's nearest bone segment (a bone spans from its joint to each child's; a leaf is its joint alone).
	Out.NearestOwner.Init(INDEX_NONE, NT);
	{
		TArray<TPair<FVector3d, FVector3d>> Segs;
		TArray<int32> SegOwner;
		TArray<bool> bHasChild;
		bHasChild.Init(false, NB);
		for (int32 I = 0; I < NB; ++I)
		{
			const int32 P = Skeleton.Bones[I].Parent;
			if (P < 0) continue;
			bHasChild[P] = true;
			Segs.Add({Skeleton.Bones[P].Component.GetLocation(), Skeleton.Bones[I].Component.GetLocation()});
			SegOwner.Add(P);
		}
		for (int32 I = 0; I < NB; ++I)
		{
			if (bHasChild[I]) continue;
			Segs.Add({Skeleton.Bones[I].Component.GetLocation(), Skeleton.Bones[I].Component.GetLocation()});
			SegOwner.Add(I);
		}
		ParallelFor(NT, [&](int32 T)
		{
			const FVector3d C = (Surface.Positions[Surface.Triangles[3 * T]] + Surface.Positions[Surface.Triangles[3 * T + 1]] + Surface.Positions[Surface.Triangles[3 * T + 2]]) / 3.0;
			double Best = 1e300;
			for (int32 S = 0; S < Segs.Num(); ++S)
			{
				const FVector3d AB = Segs[S].Value - Segs[S].Key;
				const double L2 = AB.SizeSquared();
				const double U = L2 > 0.0 ? FMath::Clamp(((C - Segs[S].Key) | AB) / L2, 0.0, 1.0) : 0.0;
				const double D = FVector3d::DistSquared(C, Segs[S].Key + U * AB);
				if (D < Best)
				{
					Best = D;
					Out.NearestOwner[T] = SegOwner[S];
				}
			}
		});
	}
	McpSpatial::FMesh Rest;
	Rest.Positions = Surface.Positions;
	Rest.Indices = Surface.Triangles;
	FBox3d Bounds(ForceInit);
	for (const FVector3d& P : Surface.Positions) Bounds += P;
	Out.Weld = 1e-6 * FMath::Max(Bounds.GetSize().Size(), 1e-3);
	if (bSelfIntersections)
	{
		// Every one of them: a pair left out here would be told as new in each pose. A suit of overlapping plates has as many
		// as it has triangles; the ceiling is for a mesh laid over itself.
		for (const TPair<int32, int32>& X : McpSpatial::CrossingTriangles(Rest, Out.Weld, 4000000, Stop))
		{
			Out.RestPairs.Add((uint64(FMath::Min(X.Key, X.Value)) << 32) | uint64(FMath::Max(X.Key, X.Value)));
			Out.RestOverlap.Add(X.Key);
			Out.RestOverlap.Add(X.Value);
		}
	}
	// Rest normals, for folds: a triangle the pose turns against its dominant bone's rotation of it has folded over.
	Out.RestNormal.SetNum(NT);
	Out.Dominant.SetNum(NT);
	for (int32 T = 0; T < NT; ++T)
	{
		const FVector3d& A = Surface.Positions[Surface.Triangles[3 * T]];
		Out.RestNormal[T] = (Surface.Positions[Surface.Triangles[3 * T + 1]] - A) ^ (Surface.Positions[Surface.Triangles[3 * T + 2]] - A);
		TMap<int32, float> Sum;
		for (int32 K = 0; K < 3; ++K)
		{
			for (const FInfluence& I : Weights[Surface.Triangles[3 * T + K]]) Sum.FindOrAdd(I.Bone) += I.Weight;
		}
		int32 Best = INDEX_NONE;
		float BestW = -1.0f;
		for (const TPair<int32, float>& S : Sum)
		{
			if (S.Value > BestW)
			{
				BestW = S.Value;
				Best = S.Key;
			}
		}
		Out.Dominant[T] = Best;
	}
	return Out;
}

TSharedPtr<FJsonObject> SweepDeformation(const FSurface& Surface, const FSkeleton& Skeleton, const TArray<TArray<FInfluence>>& Weights, const FSweepOptions& Options)
{
	const int32 NB = Skeleton.Bones.Num();
	const int32 NV = Surface.Positions.Num();
	// Each bone's region: the vertices it moves and the triangles touching them.
	TArray<int32> Count;
	Count.SetNumZeroed(NB);
	for (const TArray<FInfluence>& W : Weights)
	{
		for (const FInfluence& I : W)
		{
			if (I.Weight >= 0.01f) ++Count[I.Bone];
		}
	}
	TArray<int32> Swept;
	for (int32 B = 0; B < NB; ++B)
	{
		if (Count[B] < FMath::Max(1, int32(Options.MinBoneShare * NV))) continue;
		if (Options.Bones.Num() && !Options.Bones.Contains(Skeleton.Bones[B].Name)) continue;
		Swept.Add(B);
	}
	// The reference skin's own measures in the same poses: each bone's limits are the absolute ones or the reference's.
	TArray<FSweepLimit> Limits;
	Limits.Init({Options.MaxVolumeChange, Options.MaxFoldShare, Options.MaxTornShare, Options.MaxNewIntersections, false}, Swept.Num());
	TMap<FString, TSharedPtr<FJsonObject>> ReferenceRows;
	if (Options.Reference && Options.Reference->Num() == NV)
	{
		FSweepOptions R = Options;
		R.Reference = nullptr;
		R.MinBoneShare = 0.0;
		R.Bones.Reset();
		for (int32 B : Swept) R.Bones.Add(Skeleton.Bones[B].Name);
		const TSharedPtr<FJsonObject> Ref = SweepDeformation(Surface, Skeleton, *Options.Reference, R);
		for (const TSharedPtr<FJsonValue>& V : Ref->GetArrayField(TEXT("bones"))) ReferenceRows.Add(V->AsObject()->GetStringField(TEXT("bone")), V->AsObject());
		for (int32 K = 0; K < Swept.Num(); ++K)
		{
			const TSharedPtr<FJsonObject>* Row = ReferenceRows.Find(Skeleton.Bones[Swept[K]].Name.ToString());
			if (!Row) continue;
			FSweepLimit& L = Limits[K];
			L.bReference = true;
			if ((*Row)->HasField(TEXT("volumeChange"))) L.Volume = FMath::Max(L.Volume, (*Row)->GetNumberField(TEXT("volumeChange")) + 0.02);
			L.Folds = FMath::Max(L.Folds, (*Row)->GetNumberField(TEXT("foldShare")) + 0.002);
			L.Torn = FMath::Max(L.Torn, (*Row)->GetNumberField(TEXT("tornShare")) + 0.002);
			// Crossings by the count: 5% over the reference's, and a floor of 0.2% of the region for the few crossings a
			// small change of weights moves about.
			if ((*Row)->HasField(TEXT("newCrossings")))
			{
				L.Crossings = FMath::Max(L.Crossings, FMath::CeilToInt(1.05 * (*Row)->GetNumberField(TEXT("newCrossings")) + 0.002 * (*Row)->GetNumberField(TEXT("regionTriangles"))));
			}
		}
	}
	// Each bone's poses: the ends of its class's anatomical range about its own joint frame, or a uniform bend.
	FAnatomy Anatomy;
	FString AnatomyWhy;
	const bool bAnatomy = Options.bAnatomical && ClassifyAnatomy(Surface, Skeleton, Anatomy, AnatomyWhy);
	const FSweepRest Rest = ReadSweepRest(Surface, Skeleton, Weights, Options.bSelfIntersections, Options.Stop);
	const int32 RestCrossings = Rest.RestPairs.Num();
	// The bones each bone carries (itself and its subtree), for telling the bend closing from the surface tearing.
	TArray<TArray<bool>> Carried;
	Carried.SetNum(Swept.Num());
	for (int32 K = 0; K < Swept.Num(); ++K)
	{
		Carried[K].Init(false, NB);
		Carried[K][Swept[K]] = true;
		for (int32 I = 0; I < NB; ++I)
		{
			const int32 P = Skeleton.Bones[I].Parent;
			if (P >= 0 && P < I && Carried[K][P]) Carried[K][I] = true;
		}
	}
	// Each triangle's nearest bone segment (a bone spans from its joint to each child's; a leaf is its joint alone).
	TArray<FSweepRow> Rows;
	Rows.SetNum(Swept.Num());
	ParallelFor(Swept.Num(), [&](int32 K)
	{
		SweepBone(Surface, Skeleton, Weights, Options, Rest, bAnatomy ? &Anatomy : nullptr, Carried[K], Limits[K], Swept[K], Rows[K]);
	});
	TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	int32 VolumeFailed = 0, VolumeChecked = 0, FoldFailed = 0, CrossFailed = 0, TornFailed = 0;
	TArray<TSharedPtr<FJsonValue>> RowsJson;
	for (int32 K = 0; K < Swept.Num(); ++K)
	{
		const FSweepRow& R = Rows[K];
		VolumeChecked += R.bVolumeChecked;
		const FSweepLimit& L = Limits[K];
		VolumeFailed += R.bVolumeChecked && R.Volume > L.Volume;
		FoldFailed += R.Folds > L.Folds;
		TornFailed += R.Torn > L.Torn;
		CrossFailed += R.Crossings > L.Crossings;
		TSharedPtr<FJsonObject> J = MakeShared<FJsonObject>();
		J->SetStringField(TEXT("bone"), Skeleton.Bones[Swept[K]].Name.ToString());
		J->SetNumberField(TEXT("regionTriangles"), R.Region);
		if (R.bVolumeChecked) J->SetNumberField(TEXT("volumeChange"), R.Volume);
		J->SetNumberField(TEXT("foldShare"), R.Folds);
		J->SetNumberField(TEXT("tornShare"), R.Torn);
		J->SetNumberField(TEXT("maxStretch"), R.Stretch);
		if (!R.Class.IsEmpty()) J->SetStringField(TEXT("class"), R.Class);
		if (Options.bSelfIntersections)
		{
			J->SetNumberField(TEXT("newCrossings"), R.Crossings);
			J->SetNumberField(TEXT("contactCrossings"), R.Contact);
		}
		if (!R.WorstPose.IsEmpty()) J->SetStringField(TEXT("failsAt"), R.WorstPose);
		if (const TSharedPtr<FJsonObject>* Ref = ReferenceRows.Find(Skeleton.Bones[Swept[K]].Name.ToString()))
		{
			TSharedPtr<FJsonObject> RJ = MakeShared<FJsonObject>();
			for (const TCHAR* F : {TEXT("volumeChange"), TEXT("foldShare"), TEXT("tornShare"), TEXT("newCrossings"), TEXT("contactCrossings")})
			{
				if ((*Ref)->HasField(F)) RJ->SetNumberField(F, (*Ref)->GetNumberField(F));
			}
			J->SetObjectField(TEXT("reference"), RJ);
		}
		RowsJson.Add(MakeShared<FJsonValueObject>(J));
	}
	TSharedPtr<FJsonObject> Rules = MakeShared<FJsonObject>();
	const FString Versus = ReferenceRows.Num() ? FString(TEXT(" and do worse than the mesh's previous skin in the same poses")) : FString();
	const FString Range = bAnatomy ? FString(TEXT("posed to the ends of their anatomical range"))
		: FString::Printf(TEXT("bent %.0f or twisted %.0f degrees"), Options.BendDeg, Options.TwistDeg);
	Rules->SetObjectField(TEXT("rom_volume"), McpCharJson::Rule(VolumeChecked, VolumeFailed, FString::Printf(TEXT("%d of %d bones lose or gain over %.0f%% of their region's volume when %s%s"),
		VolumeFailed, VolumeChecked, 100.0 * Options.MaxVolumeChange, *Range, *Versus)));
	Rules->SetObjectField(TEXT("rom_folds"), McpCharJson::Rule(Swept.Num(), FoldFailed, FString::Printf(TEXT("%d of %d bones turn over more than %.2f%% of their region's triangles in some pose%s"),
		FoldFailed, Swept.Num(), 100.0 * Options.MaxFoldShare, *Versus)));
	Rules->SetObjectField(TEXT("rom_tears"), McpCharJson::Rule(Swept.Num(), TornFailed, FString::Printf(TEXT("%d of %d bones stretch more than %.2f%% of their region's triangles past %.1f times an edge's rest length in some pose%s"),
		TornFailed, Swept.Num(), 100.0 * Options.MaxTornShare, Options.MaxStretch, *Versus)));
	if (Options.bSelfIntersections)
	{
		Rules->SetObjectField(TEXT("rom_self_intersection"), McpCharJson::Rule(Swept.Num(), CrossFailed, FString::Printf(TEXT("%d of %d bones push the surface through itself within one side of their joint (more than %d new crossings over the %d of the rest pose; the two sides meeting as the bend closes is contact, not counted)%s"),
			CrossFailed, Swept.Num(), Options.MaxNewIntersections, RestCrossings, *Versus)));
	}
	Out->SetObjectField(TEXT("rules"), Rules);
	Out->SetArrayField(TEXT("bones"), RowsJson);
	int32 PoseCount = 0;
	for (const FSweepRow& R : Rows) PoseCount += R.Poses;
	Out->SetNumberField(TEXT("poses"), PoseCount);
	Out->SetStringField(TEXT("range"), bAnatomy ? TEXT("anatomical") : TEXT("uniform"));
	Out->SetBoolField(TEXT("againstReference"), ReferenceRows.Num() > 0);
	if (Options.bAnatomical && !bAnatomy) Out->SetStringField(TEXT("rangeNote"), FString::Printf(TEXT("uniform bends: %s"), *AnatomyWhy));
	Out->SetNumberField(TEXT("restCrossings"), RestCrossings);
	return Out;
}
} // namespace McpAutoRig
