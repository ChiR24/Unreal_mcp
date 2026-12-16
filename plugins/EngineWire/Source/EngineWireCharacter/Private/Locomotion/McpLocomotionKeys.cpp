// Copyright (c) 2025 EngineWire Contributors
//
// A clip read key by key in component space, and a sequence's bone tracks written from such keys: what compile_foot_lock
// compile_physics_animation and compile_squash_stretch read their source with and write their result with.

#include "Locomotion/McpLocomotionClip.h"

#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "AnimPose.h"
#include "Domains/Animation/Assets/McpAnimProceduralTracks.h"

namespace McpLocomotion
{
double ClipTime(double Time, double Length, bool bWrap)
{
	if (Length <= 0.0) return 0.0;
	return bWrap ? FMath::Fmod(Time, Length) : FMath::Min(Time, Length);
}

TArray<TArray<FTransform>> ReadKeys(UAnimSequence* Source, const FReferenceSkeleton& Ref, int32 NK, double Dt, bool bWrap)
{
	TArray<TArray<FTransform>> Pose;
	Pose.SetNum(NK);
	FAnimPoseEvaluationOptions Eval;
	Eval.bExtractRootMotion = false;
	FAnimPose P;
	const double Length = Source->GetPlayLength();
	for (int32 K = 0; K < NK; ++K)
	{
		UAnimPoseExtensions::GetAnimPoseAtTime(Source, ClipTime(K * Dt, Length, bWrap), Eval, P);
		Pose[K].SetNum(Ref.GetNum());
		for (int32 B = 0; B < Ref.GetNum(); ++B) Pose[K][B] = UAnimPoseExtensions::GetBonePose(P, Ref.GetBoneName(B), EAnimPoseSpaces::World);
	}
	return Pose;
}

void WriteLocalTracks(UAnimSequence* Sequence, const FReferenceSkeleton& Ref, int32 KeyRate, const TArray<TArray<FTransform>>& Local, const TCHAR* What)
{
	const int32 NK = Local.Num();
	McpAnimationHandlers::FMcpAnimModelEdit Edit(*Sequence, What);
	IAnimationDataController& Data = Sequence->GetController();
	Data.SetFrameRate(FFrameRate(KeyRate, 1), false);
#if MCP_HAS_ANIM_DATA_FRAME_COUNT
	Data.SetNumberOfFrames(FFrameNumber(NK - 1), false);
#else
	Data.SetPlayLength(static_cast<float>(NK - 1) / KeyRate, false);
#endif
	const FReferenceSkeleton& SkelRef = Sequence->GetSkeleton()->GetReferenceSkeleton();
	for (int32 B = 0; B < Ref.GetNum(); ++B)
	{
		const FName Name = Ref.GetBoneName(B);
		if (SkelRef.FindBoneIndex(Name) == INDEX_NONE) continue;
		TArray<FVector> Pos, Scale;
		TArray<FQuat> Rot;
		for (int32 K = 0; K < NK; ++K)
		{
			Pos.Add(Local[K][B].GetLocation());
			FQuat Q = Local[K][B].GetRotation();
			Q.Normalize();
			Rot.Add(Q);
			Scale.Add(Local[K][B].GetScale3D());
		}
#if MCP_HAS_ANIM_DATA_FRAME_COUNT
		if (!Data.GetModel()->IsValidBoneTrackName(Name)) Data.AddBoneCurve(Name, false);
#else
		bool bHad = false;
		McpAnimationHandlers::McpEnsureBoneTrack(Sequence, Name, bHad);
#endif
		Data.SetBoneTrackKeys(Name, Pos, Rot, Scale, false);
	}
}

void WriteTracks(UAnimSequence* Sequence, const FReferenceSkeleton& Ref, int32 KeyRate, const TArray<TArray<FTransform>>& Output, const TCHAR* What)
{
	TArray<TArray<FTransform>> Local;
	Local.SetNum(Output.Num());
	for (int32 K = 0; K < Output.Num(); ++K)
	{
		Local[K].SetNum(Ref.GetNum());
		for (int32 B = 0; B < Ref.GetNum(); ++B)
		{
			const int32 Parent = Ref.GetParentIndex(B);
			Local[K][B] = Parent == INDEX_NONE ? Output[K][B] : Output[K][B].GetRelativeTransform(Output[K][Parent]);
		}
	}
	WriteLocalTracks(Sequence, Ref, KeyRate, Local, What);
}
} // namespace McpLocomotion
