// Copyright (c) 2025 EngineWire Contributors
//
// A clip read key by key in component space, and a sequence's bone tracks written from such keys: what compile_foot_lock
// compile_physics_animation and compile_squash_stretch read their source with and write their result with. A bake is
// written into a copy of its source staged in the transient package, its frame rate and length read back, and moved to
// its output only once it is known good (McpMoveStagedToOutput).

#include "Locomotion/McpLocomotionClip.h"

#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "AnimPose.h"
#include "Domains/Animation/Assets/McpAnimProceduralTracks.h"
#include "UObject/Package.h"

namespace McpLocomotion
{
namespace
{
// Every bone of Ref the sequence's skeleton has keyed from LocalAt(K, B), the pose relative to the parent, over NK keys
// at KeyRate. The rate and length go through core's SetAnimSequenceFrames: the engine refuses a rate that is neither a
// multiple nor a factor of the one a sequence holding data already has (24 or 25 fps to 60, 29.97 to 120) and keeps the
// old one silently, which played the keys stretched over a longer clip; core reaches it through their common multiple.
void WriteBoneKeys(UAnimSequence* Sequence, const FReferenceSkeleton& Ref, int32 KeyRate, int32 NK, TFunctionRef<FTransform(int32, int32)> LocalAt, const TCHAR* What)
{
	McpAnimationHandlers::FMcpAnimModelEdit Edit(*Sequence, What);
	IAnimationDataController& Data = Sequence->GetController();
	McpAnimationHandlers::SetAnimSequenceFrames(Sequence, NK - 1, KeyRate);
	const FReferenceSkeleton& SkelRef = Sequence->GetSkeleton()->GetReferenceSkeleton();
	TArray<FVector> Pos, Scale;
	TArray<FQuat> Rot;
	for (int32 B = 0; B < Ref.GetNum(); ++B)
	{
		const FName Name = Ref.GetBoneName(B);
		if (SkelRef.FindBoneIndex(Name) == INDEX_NONE) continue;
		Pos.Reset(NK);
		Rot.Reset(NK);
		Scale.Reset(NK);
		for (int32 K = 0; K < NK; ++K)
		{
			const FTransform Local = LocalAt(K, B);
			Pos.Add(Local.GetLocation());
			FQuat Q = Local.GetRotation();
			Q.Normalize();
			Rot.Add(Q);
			Scale.Add(Local.GetScale3D());
		}
		// Recorded in the edit's transaction, as the length is: undone, the keys and the length they fill go back together.
#if MCP_HAS_ANIM_DATA_FRAME_COUNT
		if (!Data.GetModel()->IsValidBoneTrackName(Name)) Data.AddBoneCurve(Name);
#else
		bool bHad = false;
		McpAnimationHandlers::McpEnsureBoneTrack(Sequence, Name, bHad);
#endif
		Data.SetBoneTrackKeys(Name, Pos, Rot, Scale);
	}
}
} // namespace

double ClipTime(double Time, double Length, bool bWrap)
{
	if (Length <= 0.0) return 0.0;
	if (!bWrap || Time <= Length) return FMath::Clamp(Time, 0.0, Length);
	// Past the end of a looping clip: the time into its cycle. A key on a cycle's end reads the end, its last key, not the
	// start: a clip whose root travels would otherwise jump back there.
	const double Into = FMath::Fmod(Time, Length);
	return Into <= 1e-6 ? Length : Into;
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

double ReadBackError(UAnimSequence* Sequence, const FReferenceSkeleton& Ref, double Dt, const TArray<TArray<FTransform>>& Expected)
{
	// Key by key, as ReadKeys reads them, without holding the whole clip again.
	FAnimPoseEvaluationOptions Eval;
	Eval.bExtractRootMotion = false;
	FAnimPose P;
	const double Length = Sequence->GetPlayLength();
	double Error = 0.0;
	for (int32 K = 0; K < Expected.Num(); ++K)
	{
		UAnimPoseExtensions::GetAnimPoseAtTime(Sequence, ClipTime(K * Dt, Length, false), Eval, P);
		for (int32 B = 0; B < Ref.GetNum() && B < Expected[K].Num(); ++B)
		{
			Error = FMath::Max(Error, FVector3d::Dist(UAnimPoseExtensions::GetBonePose(P, Ref.GetBoneName(B), EAnimPoseSpaces::World).GetLocation(), Expected[K][B].GetLocation()));
		}
	}
	return Error;
}

void WriteTracks(UAnimSequence* Sequence, const FReferenceSkeleton& Ref, int32 KeyRate, const TArray<TArray<FTransform>>& Output, const TCHAR* What)
{
	WriteBoneKeys(Sequence, Ref, KeyRate, Output.Num(), [&Output, &Ref](int32 K, int32 B)
	{
		const int32 Parent = Ref.GetParentIndex(B);
		return Parent == INDEX_NONE ? Output[K][B] : Output[K][B].GetRelativeTransform(Output[K][Parent]);
	}, What);
}

void WriteLocalTracks(UAnimSequence* Sequence, const FReferenceSkeleton& Ref, int32 KeyRate, const TArray<TArray<FTransform>>& Local, const TCHAR* What)
{
	WriteBoneKeys(Sequence, Ref, KeyRate, Local.Num(), [&Local](int32 K, int32 B) { return Local[K][B]; }, What);
}

bool CheckWritten(const UAnimSequence* Sequence, int32 KeyRate, int32 NK, FString& OutError)
{
	const FFrameRate Rate = Sequence->GetDataModel()->GetFrameRate();
	const double Length = Sequence->GetPlayLength(), Asked = static_cast<double>(NK - 1) / KeyRate;
	if (Rate == FFrameRate(KeyRate, 1) && FMath::Abs(Length - Asked) <= 1e-4) return true;
	OutError = FString::Printf(TEXT("The sequence written holds %s over %.4f s, not the %d fps over %.4f s its %d keys take; it was not kept, and nothing was changed."),
		*Rate.ToPrettyText().ToString(), Length, KeyRate, Asked, NK);
	return false;
}

UAnimSequence* StageSequence(UAnimSequence* Source)
{
	UPackage* Staging = GetTransientPackage();
	return DuplicateObject<UAnimSequence>(Source, Staging, MakeUniqueObjectName(Staging, UAnimSequence::StaticClass(), FName(*(Source->GetName() + TEXT("_Baked")))));
}

bool BakeCapped(double Seconds, double Rate, FString& OutError)
{
	const double Keys = Seconds * Rate;
	if (Keys <= MaxBakeKeys + 0.5) return true;
	OutError = FString::Printf(TEXT("%.2f s at %.0f Hz is %.0f keys, past the %d a bake takes (each key a full pose, solved on the editor's thread): bake a shorter stretch or at a lower rate."),
		Seconds, Rate, Keys, MaxBakeKeys);
	return false;
}
} // namespace McpLocomotion
