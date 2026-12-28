// Copyright (c) 2025 EngineWire Contributors

#include "Rig/McpAutoRig.h"

#include "Async/ParallelFor.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "McpCharJson.h"

namespace McpAutoRig
{
TSharedPtr<FJsonObject> AuditSkin(const FSurface& Surface, const FSkeleton& Skeleton, const TArray<TArray<FInfluence>>& Weights, const FAuditOptions& Options)
{
	TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	TSharedPtr<FJsonObject> Rules = MakeShared<FJsonObject>();
	const int32 NV = Surface.Positions.Num();
	int32 Partition = 0, Bounds = 0, Influences = 0, Unweighted = 0, MostInfluences = 0;
	double WorstSum = 0.0;
	for (const TArray<FInfluence>& W : Weights)
	{
		double Sum = 0.0;
		bool bOut = false;
		for (const FInfluence& I : W)
		{
			Sum += I.Weight;
			bOut |= I.Weight < -1e-6f || I.Weight > 1.0f + 1e-6f;
		}
		MostInfluences = FMath::Max(MostInfluences, W.Num());
		Unweighted += W.Num() == 0 || Sum <= 0.0;
		Partition += W.Num() && FMath::Abs(Sum - 1.0) > 2e-3;
		WorstSum = FMath::Max(WorstSum, W.Num() ? FMath::Abs(Sum - 1.0) : 1.0);
		Bounds += bOut;
		Influences += W.Num() > Options.MaxInfluences;
	}
	Rules->SetObjectField(TEXT("partition"), McpCharJson::Rule(NV, Partition, FString::Printf(TEXT("%d vertices' weights do not sum to one (worst off by %.4f)"), Partition, WorstSum)));
	Rules->SetObjectField(TEXT("bounds"), McpCharJson::Rule(NV, Bounds, FString::Printf(TEXT("%d vertices have a weight outside 0 to 1"), Bounds)));
	Rules->SetObjectField(TEXT("influences"), McpCharJson::Rule(NV, Influences, FString::Printf(TEXT("%d vertices have more than %d influences (most %d)"), Influences, Options.MaxInfluences, MostInfluences)));
	Rules->SetObjectField(TEXT("unweighted"), McpCharJson::Rule(NV, Unweighted, FString::Printf(TEXT("%d vertices follow no bone"), Unweighted)));
	// Leak: a vertex whose dominant bone it cannot see through the solid (a hand's weight on the thigh it rests by).
	{
		McpSpatial::FWindingNumber Winding;
		Winding.Build(Surface.Positions, Surface.Triangles, 2.0, 2, Options.Sweep.Stop);
		TArray<FVector3d> Joints;
		for (const FBone& B : Skeleton.Bones) Joints.Add(B.Component.GetLocation());
		// Each bone as points along its segments to its children (its joint alone for a leaf), only those inside.
		TArray<FVector3d> BonePoints;
		TArray<int32> BoneOfPoint;
		for (int32 B = 0; B < Skeleton.Bones.Num(); ++B)
		{
			bool bLeaf = true;
			for (int32 C = 0; C < Skeleton.Bones.Num(); ++C)
			{
				if (Skeleton.Bones[C].Parent != B) continue;
				bLeaf = false;
				for (int32 K = 0; K < 16; ++K)
				{
					BonePoints.Add(FMath::Lerp(Joints[B], Joints[C], K / 16.0));
					BoneOfPoint.Add(B);
				}
			}
			if (bLeaf)
			{
				BonePoints.Add(Joints[B]);
				BoneOfPoint.Add(B);
			}
		}
		TArray<double> PointW;
		PointW.SetNumZeroed(BonePoints.Num());
		Winding.QueryMany(BonePoints, PointW);
		TArray<TArray<FVector3d>> Inside;
		Inside.SetNum(Skeleton.Bones.Num());
		for (int32 I = 0; I < BonePoints.Num(); ++I)
		{
			if (FMath::Abs(PointW[I]) >= 0.5) Inside[BoneOfPoint[I]].Add(BonePoints[I]);
		}
		const int32 Samples = 6;
		TArray<FVector3d> Probe;
		TArray<int32> ProbeVertex;
		// Each sample is a winding number, a fifth of a millisecond among the plates of a suit: a large mesh is judged by every
		// so many of its vertices, so many that 200 of them leak where the allowed share does.
		const int32 Every = FMath::Max(1, FMath::FloorToInt32(NV * Options.LeakShare / 200.0));
		for (int32 V = 0; V < NV; V += Every)
		{
			if (Weights[V].Num() == 0) continue;
			int32 Best = Weights[V][0].Bone;
			float BestWeight = Weights[V][0].Weight;
			for (const FInfluence& I : Weights[V])
			{
				if (I.Weight > BestWeight)
				{
					BestWeight = I.Weight;
					Best = I.Bone;
				}
			}
			if (Inside[Best].Num() == 0) continue; // a bone outside the solid cannot be seen through it
			// The nearest point of the bone inside the solid.
			const FVector3d P = Surface.Positions[V];
			FVector3d Q = Inside[Best][0];
			for (const FVector3d& X : Inside[Best])
			{
				if (FVector3d::DistSquared(P, X) < FVector3d::DistSquared(P, Q)) Q = X;
			}
			for (int32 S = 1; S <= Samples; ++S)
			{
				Probe.Add(FMath::Lerp(P, Q, (S + 0.5) / (Samples + 1.0)));
				ProbeVertex.Add(V);
			}
		}
		TArray<double> W;
		W.SetNumZeroed(Probe.Num());
		Winding.QueryMany(Probe, W);
		TSet<int32> Leaking;
		TSet<int32> Checked;
		for (int32 I = 0; I < Probe.Num(); ++I)
		{
			Checked.Add(ProbeVertex[I]);
			if (FMath::Abs(W[I]) < 0.5) Leaking.Add(ProbeVertex[I]);
		}
		const double Share = Checked.Num() ? double(Leaking.Num()) / Checked.Num() : 0.0;
		Rules->SetObjectField(TEXT("leak"), McpCharJson::Rule(Checked.Num(), Share > Options.LeakShare ? Leaking.Num() : 0, FString::Printf(TEXT("%d vertices (%.2f%%) cannot see their dominant bone through the solid (allowed %.2f%%)%s"),
			Leaking.Num(), 100.0 * Share, 100.0 * Options.LeakShare, Every > 1 ? *FString::Printf(TEXT(", judged by one vertex in %d"), Every) : TEXT(""))));
		Out->SetNumberField(TEXT("leakShare"), Share);
	}
	// Symmetry, where the mesh is symmetric.
	const FMirror Mirror = FindMirror(Surface, Skeleton);
	if (Mirror.Axis != INDEX_NONE)
	{
		double Err = 0.0;
		int32 Pairs = 0;
		for (int32 V = 0; V < NV; ++V)
		{
			const int32 MV = Mirror.Vertex[V];
			if (MV == INDEX_NONE) continue;
			TMap<int32, float> Mine, Theirs;
			for (const FInfluence& I : Weights[V]) Mine.FindOrAdd(I.Bone) += I.Weight;
			for (const FInfluence& I : Weights[MV]) Theirs.FindOrAdd(Mirror.Bone[I.Bone]) += I.Weight;
			double D = 0.0;
			for (const TPair<int32, float>& M : Mine) D += FMath::Abs(M.Value - Theirs.FindRef(M.Key));
			for (const TPair<int32, float>& T : Theirs) D += Mine.Contains(T.Key) ? 0.0 : T.Value;
			Err += 0.5 * D;
			++Pairs;
		}
		const double Mean = Pairs ? Err / Pairs : 0.0;
		Rules->SetObjectField(TEXT("symmetry"), McpCharJson::Rule(Pairs, Mean > Options.SymmetryTolerance ? 1 : 0, FString::Printf(TEXT("mirror vertices across %s = %.2f differ by %.4f in weight on average (allowed %.4f)"),
			Mirror.Axis == 0 ? TEXT("X") : (Mirror.Axis == 1 ? TEXT("Y") : TEXT("Z")), Mirror.Plane, Mean, Options.SymmetryTolerance)));
		Out->SetNumberField(TEXT("symmetryError"), Mean);
		Out->SetStringField(TEXT("mirrorAxis"), Mirror.Axis == 0 ? TEXT("x") : (Mirror.Axis == 1 ? TEXT("y") : TEXT("z")));
	}
	if (Options.bSweep)
	{
		const TSharedPtr<FJsonObject> Sweep = SweepDeformation(Surface, Skeleton, Weights, Options.Sweep);
		for (const auto& Pair : Sweep->GetObjectField(TEXT("rules"))->Values) Rules->SetField(FString(*Pair.Key), Pair.Value);
		Out->SetArrayField(TEXT("rom"), Sweep->GetArrayField(TEXT("bones")));
		Out->SetNumberField(TEXT("poses"), Sweep->GetNumberField(TEXT("poses")));
		Out->SetStringField(TEXT("range"), Sweep->GetStringField(TEXT("range")));
		Out->SetBoolField(TEXT("againstReference"), Sweep->GetBoolField(TEXT("againstReference")));
	}
	int32 Failed = 0;
	for (const auto& Pair : Rules->Values)
	{
		Failed += Pair.Value->AsObject()->GetNumberField(TEXT("failed")) > 0;
	}
	Out->SetStringField(TEXT("verdict"), Failed ? TEXT("fail") : TEXT("pass"));
	Out->SetNumberField(TEXT("failedRules"), Failed);
	Out->SetObjectField(TEXT("rules"), Rules);
	Out->SetNumberField(TEXT("vertices"), NV);
	Out->SetNumberField(TEXT("maxInfluencesSeen"), MostInfluences);
	return Out;
}
} // namespace McpAutoRig
