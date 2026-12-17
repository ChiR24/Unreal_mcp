// Copyright (c) 2025 EngineWire Contributors
//
// compile_physics_animation around its simulation (McpPhysAnimActions): the stretch of the clip a bake covers, the hits
// it is asked for, and the baked sequence. The sequence is written into a copy of the clip staged in the transient
// package, its frame rate and length read back, and moved over the previous output only once it holds what was asked:
// a bake refused on the way leaves that output as it was.

#include "PhysAnim/McpPhysAnim.h"
#include "Locomotion/McpLocomotionClip.h"
#include "McpCharJson.h"

#include "Animation/AnimSequence.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/SkeletalMesh.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetOutputs.h"
#include "PhysicsEngine/PhysicsAsset.h"
#include "Safety/McpSafeOperationsAssetSave.h"

namespace McpPhysAnim
{
namespace
{
// How far a looping clip's root may end from where it starts and still come round without a visible jump: cm, degrees.
constexpr double LoopRootCm = 1.0;
constexpr double LoopRootDeg = 1.0;
} // namespace

bool ReadSpan(const TSharedPtr<FJsonObject>& Payload, FBakeInput& In, int32 Rate, double& OutSeconds, int32& OutKeys, FString& OutError, FString& OutCode)
{
	const double Length = In.Sequence->GetPlayLength();
	In.bWrap = MCP_SEQUENCE_LOOPS(*In.Sequence);
	OutSeconds = McpCharJson::Number(Payload, TEXT("seconds"), Length, In.Dt, In.bWrap ? 60.0 : FMath::Max(Length, In.Dt));
	if (In.bWrap)
	{
		// A loop whose root travels comes round with its root back where it started: the kept bodies would be pulled
		// there in one step and the baked root would jump. Such a clip plays once, its last key held, and a bake past
		// its end is refused.
		const TArray<TArray<FTransform>> Ends = McpLocomotion::ReadKeys(In.Sequence, In.Mesh->GetRefSkeleton(), 2, Length);
		const FTransform& Start = Ends[0][0];
		const FTransform& End = Ends[1][0];
		if (FVector3d::Dist(Start.GetLocation(), End.GetLocation()) > LoopRootCm || FMath::RadiansToDegrees(Start.GetRotation().AngularDistance(End.GetRotation())) > LoopRootDeg)
		{
			In.bWrap = false;
			if (OutSeconds > Length + 0.5 * In.Dt)
			{
				OutError = FString::Printf(TEXT("%s loops with its root %.1f cm and %.1f degrees from where it starts: played past its %.3f s its root would jump back. Bake at most its length (seconds %.3f)."),
					*In.Sequence->GetName(), FVector3d::Dist(Start.GetLocation(), End.GetLocation()), FMath::RadiansToDegrees(Start.GetRotation().AngularDistance(End.GetRotation())), Length, Length);
				OutCode = TEXT("ROOT_MOTION_LOOP");
				return false;
			}
		}
	}
	if (!McpLocomotion::BakeCapped(OutSeconds, Rate, OutError))
	{
		OutCode = TEXT("TOO_MANY_KEYS");
		return false;
	}
	OutKeys = FMath::Max(2, FMath::RoundToInt(OutSeconds * Rate) + 1);
	return true;
}

bool ReadHits(const TSharedPtr<FJsonObject>& Payload, FBakeInput& In, const TArray<FDrive>& Driven, double Seconds, FString& OutError, FString& OutCode)
{
	const FReferenceSkeleton& Ref = In.Mesh->GetRefSkeleton();
	// Hits: given, or one from the front at three tenths of the bake on the trunk at three fifths of its length.
	const TArray<TSharedPtr<FJsonValue>>* HitList = nullptr;
	if (Payload->TryGetArrayField(TEXT("hits"), HitList))
	{
		for (const TSharedPtr<FJsonValue>& V : *HitList)
		{
			const TSharedPtr<FJsonObject>* O = nullptr;
			if (!V.IsValid() || !V->TryGetObject(O)) continue;
			FHit H;
			H.Bone = FName(*McpCharJson::String(*O, TEXT("bone"), TEXT("")));
			H.Speed = McpCharJson::Number(*O, TEXT("speed"), 300.0, 0.0, 5000.0);
			H.Time = McpCharJson::Number(*O, TEXT("time"), 0.3 * Seconds, In.Dt, Seconds);
			const TArray<TSharedPtr<FJsonValue>>* From = nullptr;
			if ((*O)->TryGetArrayField(TEXT("from"), From) && From->Num() == 3) H.From = FVector3d((*From)[0]->AsNumber(), (*From)[1]->AsNumber(), (*From)[2]->AsNumber());
			In.Hits.Add(H);
		}
	}
	else
	{
		FHit H;
		H.Bone = TrunkBone(Ref, In.Animated[0], In.Keep, Driven, 0.6);
		H.Time = 0.3 * Seconds;
		In.Hits.Add(H);
	}
	const int32 Keep = Ref.FindBoneIndex(In.Keep);
	for (FHit& H : In.Hits)
	{
		H.From = H.From.GetSafeNormal();
		H.Body = In.Asset->FindBodyIndex(H.Bone);
		if (H.Body == INDEX_NONE || H.From.IsNearlyZero())
		{
			OutError = FString::Printf(TEXT("A hit needs a bone with a body in %s and a direction it comes from (bone %s)"), *In.Asset->GetName(), *H.Bone.ToString());
			OutCode = TEXT("BONE_NOT_FOUND");
			return false;
		}
		// Only the bodies below the kept bone simulate (the scene's SetAllBodiesBelowSimulatePhysics, itself excluded):
		// an impulse on a kept body moves nothing, yet would count as energy put in and as a hit recovered from.
		if (!Ref.BoneIsChildOf(Ref.FindBoneIndex(H.Bone), Keep))
		{
			OutError = FString::Printf(TEXT("A hit on %s lands on a body that follows the clip: %s and the bodies above it are kept to it. Hit a bone below %s, or give another keepBone."),
				*H.Bone.ToString(), *In.Keep.ToString(), *In.Keep.ToString());
			OutCode = TEXT("BODY_NOT_SIMULATED");
			return false;
		}
	}
	return true;
}

bool WriteBake(const FBakeInput& In, const FBakeOutput& Out, int32 Rate, const FString& OutputPath, bool bSave, double& OutWriteError, const TSharedPtr<FJsonObject>& Result,
	FString& OutError, FString& OutCode)
{
	const FReferenceSkeleton& Ref = In.Mesh->GetRefSkeleton();
	UAnimSequence* Baked = McpLocomotion::StageSequence(In.Sequence);
	if (!Baked)
	{
		OutError = FString::Printf(TEXT("A copy of %s to bake into could not be made"), *In.Sequence->GetName());
		OutCode = TEXT("BUILD_FAILED");
		return false;
	}
	McpLocomotion::WriteTracks(Baked, Ref, Rate, Out.Pose, TEXT("Physics animation"));
	if (!McpLocomotion::CheckWritten(Baked, Rate, Out.Pose.Num(), OutError))
	{
		McpDiscardStaged(Baked);
		OutCode = TEXT("FRAME_RATE_REFUSED");
		return false;
	}
	// Read back at the keys: the written clip is the simulated pose.
	OutWriteError = McpLocomotion::ReadBackError(Baked, Ref, In.Dt, Out.Pose);
	bool bReplaced = false;
	if (!McpMoveStagedToOutput(Baked, OutputPath, UAnimSequence::StaticClass(), In.Sequence, bReplaced, OutError, OutCode))
	{
		McpDiscardStaged(Baked);
		return false;
	}
	Result->SetStringField(TEXT("animationPath"), Baked->GetPathName());
	Result->SetNumberField(TEXT("seconds"), McpCharJson::RoundTo(Baked->GetPlayLength(), 0.001));
	Result->SetBoolField(TEXT("replaced"), bReplaced);
	Result->SetBoolField(TEXT("saved"), bSave && McpSafeOperations::McpSafeAssetSave(Baked));
	return true;
}
} // namespace McpPhysAnim
