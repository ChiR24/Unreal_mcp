// Copyright (c) 2025 EngineWire Contributors
//
// animation_physics compile_squash_stretch: a clip's bone chains stretched and squashed key by key (StretchPose), by
// keyed amounts or by how fast each chain moves, written as a new sequence with the bones' scale tracks, read back,
// and proved on the mesh's own skin: each chain's region skinned in every key holds its volume, where the same
// stretch without thinning across does not. The cross-section is s^-t with t solved per key on the skin itself
// (HoldVolume): the rigid 1/sqrt(s) holds a region bound to its chain alone, not one smooth weights share.

#include "Stylized/McpStylizedSkin.h"
#include "Locomotion/McpLocomotionClip.h"
#include "Rig/McpAutoRigActions.h"
#include "McpCharJson.h"

#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/SkeletalMesh.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPPaths.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPaths.h"

namespace McpStylized
{
namespace
{
struct FAskedChain
{
	FChain Chain;
	TArray<FVector2D> Keys;   // (time, stretch); empty with velocity
	bool bVelocity = false;
	double Gain = 0.15, Min = 1.0, Max = 1.6;  // velocity: s = clamp(1 + gain x speed in m/s)
	bool bAlongMotion = false;
	TArray<int32> Region;     // triangles its segments hold most
};

double StretchAt(const FAskedChain& C, double T)
{
	if (C.Keys.Num() == 1 || T <= C.Keys[0].X) return C.Keys[0].Y;
	for (int32 I = 1; I < C.Keys.Num(); ++I)
	{
		if (T <= C.Keys[I].X) return FMath::Lerp(C.Keys[I - 1].Y, C.Keys[I].Y, (T - C.Keys[I - 1].X) / FMath::Max(1e-9, C.Keys[I].X - C.Keys[I - 1].X));
	}
	return C.Keys.Last().Y;
}

bool ReadChains(const TSharedPtr<FJsonObject>& Payload, const FReferenceSkeleton& Ref, TArray<FAskedChain>& Out, FString& Why)
{
	const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
	if (!Payload->TryGetArrayField(TEXT("chains"), Items) || Items->Num() == 0) { Why = TEXT("chains: give at least one {start, end, stretch | velocity}"); return false; }
	for (const TSharedPtr<FJsonValue>& V : *Items)
	{
		const TSharedPtr<FJsonObject> O = V->AsObject();
		FAskedChain C;
		const FString Start = McpCharJson::String(O, TEXT("start"), TEXT("")), End = McpCharJson::String(O, TEXT("end"), TEXT(""));
		const int32 S = Ref.FindBoneIndex(FName(*Start));
		int32 B = Ref.FindBoneIndex(FName(*End));
		while (B != INDEX_NONE && B != S) { C.Chain.Bones.Insert(B, 0); B = Ref.GetParentIndex(B); }
		if (S == INDEX_NONE || B != S || C.Chain.Bones.IsEmpty()) { Why = FString::Printf(TEXT("chains: %s is not a bone below %s"), *End, *Start); return false; }
		C.Chain.Bones.Insert(S, 0);
		C.Chain.Name = McpCharJson::String(O, TEXT("name"), *Start);
		double Constant = 0.0;
		const TArray<TSharedPtr<FJsonValue>>* Keys = nullptr;
		const TSharedPtr<FJsonObject>* Velocity = nullptr;
		if (O->TryGetNumberField(TEXT("stretch"), Constant)) C.Keys.Add(FVector2D(0.0, Constant));
		else if (O->TryGetArrayField(TEXT("stretch"), Keys))
		{
			for (const TSharedPtr<FJsonValue>& K : *Keys)
			{
				const TArray<TSharedPtr<FJsonValue>>& Pair = K->AsArray();
				if (Pair.Num() == 2) C.Keys.Add(FVector2D(Pair[0]->AsNumber(), Pair[1]->AsNumber()));
			}
			C.Keys.Sort([](const FVector2D& A, const FVector2D& B) { return A.X < B.X; });
		}
		else if (O->TryGetObjectField(TEXT("velocity"), Velocity))
		{
			C.bVelocity = true;
			C.Gain = McpCharJson::Number(*Velocity, TEXT("gain"), C.Gain, 0.0, 10.0);
			C.Min = McpCharJson::Number(*Velocity, TEXT("min"), C.Min, 0.1, 1.0);
			C.Max = McpCharJson::Number(*Velocity, TEXT("max"), C.Max, 1.0, 10.0);
		}
		if (!C.bVelocity && C.Keys.IsEmpty()) { Why = FString::Printf(TEXT("chains.%s: give stretch (a number or [[time, value], ...]) or velocity {gain, min, max}"), *C.Chain.Name); return false; }
		for (const FVector2D& K : C.Keys)
		{
			if (K.Y < 0.1 || K.Y > 10.0) { Why = FString::Printf(TEXT("chains.%s: stretch %.3f is outside 0.1 to 10"), *C.Chain.Name, K.Y); return false; }
		}
		C.bAlongMotion = McpCharJson::String(O, TEXT("axis"), C.bVelocity ? TEXT("motion") : TEXT("chord")) == TEXT("motion");
		Out.Add(MoveTemp(C));
	}
	return true;
}

double Volume(const TArray<FVector3d>& P, const TArray<int32>& Tris, const TArray<int32>& Region, const FVector3d& O)
{
	double V = 0.0;
	for (const int32 Tr : Region) V += ((P[Tris[3 * Tr]] - O) | ((P[Tris[3 * Tr + 1]] - O) ^ (P[Tris[3 * Tr + 2]] - O))) / 6.0;
	return V;
}
} // namespace

bool HandleCompileSquashStretch(UEngineWireSubsystem& Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	FString SourcePath, Why, Code;
	Payload->TryGetStringField(TEXT("animationPath"), SourcePath);
	UAnimSequence* Sequence = Cast<UAnimSequence>(McpLoadAsset(SanitizeProjectRelativePath(SourcePath)));
	if (!Sequence || !Sequence->GetSkeleton())
	{
		Self.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("No animation sequence at %s"), *SourcePath), SourcePath.IsEmpty() ? TEXT("MISSING_PARAMETER") : TEXT("ASSET_NOT_FOUND"));
		return true;
	}
	const TSharedPtr<FJsonObject> MeshPayload = MakeShared<FJsonObject>(*Payload);
	if (!Payload->HasField(TEXT("skeletalMeshPath")))
	{
		USkeletalMesh* Preview = Sequence->GetSkeleton()->GetPreviewMesh(true);
		MeshPayload->SetStringField(TEXT("skeletalMeshPath"), Preview ? Preview->GetPathName() : FString());
	}
	McpAutoRig::FTarget T;
	TArray<FAskedChain> Chains;
	if (!McpAutoRig::LoadTarget(MeshPayload, false, T, Why, Code))
	{
		Self.SendAutomationError(Socket, RequestId, Why, Code);
		return true;
	}
	const FReferenceSkeleton& Ref = T.Mesh->GetRefSkeleton();
	if (!ReadChains(Payload, Ref, Chains, Why))
	{
		Self.SendAutomationError(Socket, RequestId, Why, Why.Contains(TEXT("not a bone")) ? TEXT("BONE_NOT_FOUND") : TEXT("INVALID_ARGUMENT"));
		return true;
	}
	const int32 Rate = static_cast<int32>(McpCharJson::Number(Payload, TEXT("rate"), 30.0, 10.0, 120.0));
	const double Dt = 1.0 / Rate;
	const int32 NK = FMath::Max(2, FMath::CeilToInt(Sequence->GetPlayLength() * Rate - 1e-6) + 1);
	TArray<int32> Parents;
	for (int32 B = 0; B < Ref.GetNum(); ++B) Parents.Add(Ref.GetParentIndex(B));
	const TArray<TArray<FTransform>> Clip = McpLocomotion::ReadKeys(Sequence, Ref, NK, Dt);
	const TArray<TArray<McpAutoRig::FInfluence>> W = McpAutoRig::WeightsOf(T);
	// Each chain's region: the triangles its segment bones (all but the last) hold most.
	for (FAskedChain& C : Chains)
	{
		TSet<int32> Segments;
		for (int32 B = 0; B + 1 < C.Chain.Bones.Num(); ++B) Segments.Add(C.Chain.Bones[B]);
		for (int32 Tr = 0; Tr < T.Surface.Triangles.Num() / 3; ++Tr)
		{
			TMap<int32, float> Sum;
			for (int32 K = 0; K < 3; ++K) for (const McpAutoRig::FInfluence& I : W[T.Surface.Triangles[3 * Tr + K]]) Sum.FindOrAdd(I.Bone) += I.Weight;
			int32 Best = INDEX_NONE;
			float BestW = -1.f;
			for (const TPair<int32, float>& S : Sum) if (S.Value > BestW) { BestW = S.Value; Best = S.Key; }
			if (Segments.Contains(Best)) C.Region.Add(Tr);
		}
	}
	TArray<TArray<FTransform>> OutLocal, OutComp;
	OutLocal.SetNum(NK);
	OutComp.SetNum(NK);
	TArray<double> MaxChange, MaxNaive, MaxRigid, MaxStretch, Reached, ThinLo, ThinHi;
	MaxChange.Init(0.0, Chains.Num()); MaxNaive.Init(0.0, Chains.Num()); MaxRigid.Init(0.0, Chains.Num()); MaxStretch.Init(1.0, Chains.Num()); Reached.Init(0.0, Chains.Num());
	// The range of t over the keys that stretch or squash the chain (at s = 1 any t is the same pose).
	ThinLo.Init(TNumericLimits<double>::Max(), Chains.Num()); ThinHi.Init(TNumericLimits<double>::Lowest(), Chains.Num());
	for (int32 K = 0; K < NK; ++K)
	{
		TArray<FTransform> Local, Comp;
		Local.SetNum(Ref.GetNum());
		for (int32 B = 0; B < Ref.GetNum(); ++B) Local[B] = Parents[B] == INDEX_NONE ? Clip[K][B] : Clip[K][B].GetRelativeTransform(Clip[K][Parents[B]]);
		ComposePose(Parents, Local, Comp);
		const TArray<FTransform> ClipComp = Comp;
		TArray<FTransform> NaiveLocal = Local, NaiveComp = Comp, RigidLocal = Local, RigidComp = Comp;
		for (int32 I = 0; I < Chains.Num(); ++I)
		{
			const FAskedChain& C = Chains[I];
			auto Centre = [&](int32 Key) { FVector3d S = FVector3d::ZeroVector; for (int32 B : C.Chain.Bones) S += Clip[FMath::Clamp(Key, 0, NK - 1)][B].GetLocation(); return S / C.Chain.Bones.Num(); };
			const FVector3d Motion = (Centre(K + 1) - Centre(K - 1)) / ((FMath::Min(K + 1, NK - 1) - FMath::Max(K - 1, 0)) * Dt);
			const double S = C.bVelocity ? FMath::Clamp(1.0 + C.Gain * Motion.Size() / 100.0, C.Min, C.Max) : StretchAt(C, K * Dt);
			const FVector3d Axis = C.bAlongMotion ? Motion.GetSafeNormal() : FVector3d::ZeroVector;
			const double Chord = FVector3d::Dist(Comp[C.Chain.Bones[0]].GetLocation(), Comp[C.Chain.Bones.Last()].GetLocation());
			const FVector3d O = ClipComp[C.Chain.Bones[0]].GetLocation();
			const double V0 = RegionVolume(T, W, ClipComp, C.Region, O);
			const double Thin = FMath::Abs(V0) < 1e-6 ? 0.5 : HoldVolume(Parents, C.Chain, S, Axis, Local, Comp,
				[&](const TArray<FTransform>& Posed) { return RegionVolume(T, W, Posed, C.Region, O) / V0 - 1.0; });
			if (!FMath::IsNearlyEqual(S, 1.0))
			{
				ThinLo[I] = FMath::Min(ThinLo[I], Thin);
				ThinHi[I] = FMath::Max(ThinHi[I], Thin);
			}
			StretchPose(Parents, C.Chain, S, Axis, Thin, Local, Comp);
			StretchPose(Parents, C.Chain, S, Axis, 0.0, NaiveLocal, NaiveComp);
			StretchPose(Parents, C.Chain, S, Axis, 0.5, RigidLocal, RigidComp);
			if (FMath::Abs(S - 1.0) > FMath::Abs(MaxStretch[I] - 1.0))
			{
				MaxStretch[I] = S;
				Reached[I] = Chord > 0.0 ? FVector3d::Dist(Comp[C.Chain.Bones[0]].GetLocation(), Comp[C.Chain.Bones.Last()].GetLocation()) / Chord : 1.0;
			}
		}
		const TArray<FVector3d> Base = SkinSurface(T, W, ClipComp), Ours = SkinSurface(T, W, Comp), Naive = SkinSurface(T, W, NaiveComp), Rigid = SkinSurface(T, W, RigidComp);
		for (int32 I = 0; I < Chains.Num(); ++I)
		{
			const FVector3d O = ClipComp[Chains[I].Chain.Bones[0]].GetLocation();
			const double V0 = Volume(Base, T.Surface.Triangles, Chains[I].Region, O);
			if (FMath::Abs(V0) < 1e-6) continue;
			MaxChange[I] = FMath::Max(MaxChange[I], FMath::Abs(Volume(Ours, T.Surface.Triangles, Chains[I].Region, O) / V0 - 1.0));
			MaxNaive[I] = FMath::Max(MaxNaive[I], FMath::Abs(Volume(Naive, T.Surface.Triangles, Chains[I].Region, O) / V0 - 1.0));
			MaxRigid[I] = FMath::Max(MaxRigid[I], FMath::Abs(Volume(Rigid, T.Surface.Triangles, Chains[I].Region, O) / V0 - 1.0));
		}
		OutLocal[K] = Local;
		OutComp[K] = Comp;
	}
	return FinishSquashStretch(Self, RequestId, Payload, Socket, Sequence, Ref, Rate, OutLocal, OutComp, Chains.Num(),
		[&](int32 I, const TSharedPtr<FJsonObject>& Row)
		{
			Row->SetStringField(TEXT("name"), Chains[I].Chain.Name);
			TArray<TSharedPtr<FJsonValue>> Bones;
			for (int32 B : Chains[I].Chain.Bones) Bones.Add(MakeShared<FJsonValueString>(Ref.GetBoneName(B).ToString()));
			Row->SetArrayField(TEXT("bones"), Bones);
			Row->SetStringField(TEXT("axis"), Chains[I].bAlongMotion ? TEXT("motion") : TEXT("chord"));
			Row->SetNumberField(TEXT("regionTriangles"), Chains[I].Region.Num());
			Row->SetNumberField(TEXT("peakStretch"), MaxStretch[I]);
			Row->SetNumberField(TEXT("reachedStretch"), Reached[I]);
			Row->SetNumberField(TEXT("volumeChange"), MaxChange[I]);
			Row->SetNumberField(TEXT("naiveVolumeChange"), MaxNaive[I]);
			Row->SetNumberField(TEXT("rigidVolumeChange"), MaxRigid[I]);
			const bool bSolved = ThinLo[I] <= ThinHi[I];
			Row->SetArrayField(TEXT("crossExponent"), {MakeShared<FJsonValueNumber>(McpCharJson::RoundTo(bSolved ? ThinLo[I] : 0.5, 0.0001)),
				MakeShared<FJsonValueNumber>(McpCharJson::RoundTo(bSolved ? ThinHi[I] : 0.5, 0.0001))});
			return MaxChange[I];
		});
}
} // namespace McpStylized
