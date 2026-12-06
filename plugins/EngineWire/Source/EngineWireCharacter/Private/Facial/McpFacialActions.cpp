// Copyright (c) 2025 EngineWire Contributors
//
// verify_facial_animation, clean_facial_animation and make_lipsync: the requests. A clean is checked before and after
// and, given the voice line, moved onto it; a lip-sync is made from the voice and checked against it.

#include "Facial/McpFacialRequest.h"

namespace McpFacial
{
bool HandleVerifyFacialAnimation(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const FRequest Request{Bridge, RequestId, Payload, Socket};
	FTake Take;
	UAnimSequence* Sequence = Source(Request, Take);
	FVoice Voice;
	bool bVoice = false;
	USkeletalMesh* Rig = nullptr;
	if (!Sequence || !Request.Voice(Take.FrameRate, Take.Frames, Voice, bVoice) || !Request.Rig(Rig))
	{
		return true;
	}
	TSet<FString> Targets(Request.Strings(TEXT("targetCurves")));
	Targets.Append(Rig ? MorphNames(*Rig) : TArray<FString>());
	const bool bTargets = Rig || Payload->HasField(TEXT("targetCurves"));
	return Request.Answer(*Sequence, Take, Verify(Take, bVoice ? &Voice : nullptr, bTargets ? &Targets : nullptr, Request.Limits()), FString(), false);
}

bool HandleCleanFacialAnimation(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const FRequest Request{Bridge, RequestId, Payload, Socket};
	FTake Take;
	UAnimSequence* From = InPlay(Request) ? nullptr : Source(Request, Take);
	FVoice Voice;
	bool bVoice = false;
	if (!From || !Request.Voice(Take.FrameRate, Take.Frames, Voice, bVoice))
	{
		return true;
	}
	const FLimits Limits = Request.Limits();
	const TSharedPtr<FJsonObject> Before = Verify(Take, bVoice ? &Voice : nullptr, nullptr, Limits);
	FCleaning Cleaning;
	Cleaning.bClamp = GetJsonBoolField(Payload, TEXT("clamp"), true);
	Cleaning.bDespike = GetJsonBoolField(Payload, TEXT("despike"), true);
	Cleaning.bFillDropouts = GetJsonBoolField(Payload, TEXT("fillDropouts"), true);
	Cleaning.bSmooth = GetJsonBoolField(Payload, TEXT("smooth"), true);
	Cleaning.MinCutoffHz = FMath::Max(0.01, GetJsonNumberField(Payload, TEXT("minCutoffHz"), Cleaning.MinCutoffHz)); // 0 froze the One Euro filter
	Cleaning.Beta = GetJsonNumberField(Payload, TEXT("beta"), Cleaning.Beta);
	// An asked shift wins; else a take that follows its voice is moved onto it.
	const TSharedPtr<FJsonObject>* Sync = nullptr;
	const bool bAlign = bVoice && GetJsonBoolField(Payload, TEXT("alignToSound"), true) && Before->TryGetObjectField(TEXT("lipSync"), Sync)
		&& (*Sync)->GetNumberField(TEXT("correlation")) >= 0.3;
	const double ShiftMs = Payload->HasField(TEXT("shiftMs")) ? -GetJsonNumberField(Payload, TEXT("shiftMs")) : bAlign ? (*Sync)->GetNumberField(TEXT("lagMs")) : 0.0;
	Cleaning.ShiftFrames = FMath::RoundToInt(ShiftMs * Take.FrameRate / 1000.0);
	const TSharedPtr<FJsonObject> Fixed = Clean(Take, Cleaning, Limits);
	UAnimSequence* Sequence = Request.Output(From->GetPackage()->GetName() + TEXT("_Clean"), From, nullptr);
	if (!Sequence)
	{
		return true;
	}
	WriteTake(*Sequence, Take, nullptr);
	const TSharedPtr<FJsonObject> Result = Verify(Take, bVoice ? &Voice : nullptr, nullptr, Limits);
	Result->SetObjectField(TEXT("before"), Summary(Before));
	Result->SetObjectField(TEXT("fixed"), Fixed);
	return Request.Answer(*Sequence, Take, Result, FString::Printf(TEXT("Cleaned %s into "), *From->GetName()), true);
}

bool HandleMakeLipSync(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const FRequest Request{Bridge, RequestId, Payload, Socket};
	USkeletalMesh* Rig = nullptr;
	if (InPlay(Request) || !Request.Rig(Rig))
	{
		return true;
	}
	const FString SoundPath = GetJsonStringField(Payload, TEXT("soundPath")), SkeletonPath = GetJsonStringField(Payload, TEXT("skeletonPath"));
	const USoundWave* Sound = Cast<USoundWave>(UEditorAssetLibrary::LoadAsset(SoundPath));
	USkeleton* Skeleton = Rig ? Rig->GetSkeleton() : Cast<USkeleton>(UEditorAssetLibrary::LoadAsset(SkeletonPath));
	if (!Sound || !Skeleton)
	{
		return Request.Fail(Sound ? TEXT("No skeleton: give meshPath or skeletonPath.") : FString::Printf(TEXT("No sound wave at '%s'."), *SoundPath), TEXT("ASSET_NOT_FOUND"));
	}
	const double FrameRate = FMath::Clamp(GetJsonNumberField(Payload, TEXT("frameRate"), 30.0), 1.0, 240.0);
	FVoice Voice;
	bool bVoice = false;
	if (!Request.Voice(FrameRate, FramesFor(*Sound, FrameRate), Voice, bVoice))
	{
		return true;
	}
	FLipSync Options;
	Options.Jaw = GetJsonStringField(Payload, TEXT("jawCurve"), Options.Jaw);
	Options.Funnel = GetJsonStringField(Payload, TEXT("funnelCurve"), Options.Funnel);
	Options.Gain = static_cast<float>(GetJsonNumberField(Payload, TEXT("gain"), Options.Gain));
	Options.Gate = static_cast<float>(GetJsonNumberField(Payload, TEXT("gate"), Options.Gate));
	Options.AttackMs = GetJsonNumberField(Payload, TEXT("attackMs"), Options.AttackMs);
	Options.ReleaseMs = GetJsonNumberField(Payload, TEXT("releaseMs"), Options.ReleaseMs);
	Options.LeadMs = GetJsonNumberField(Payload, TEXT("leadMs"), Options.LeadMs);
	const FTake Take = LipSync(Voice, FrameRate, Options);
	UAnimSequence* Sequence = Request.Output(Sound->GetPackage()->GetName() + TEXT("_LipSync"), nullptr, Skeleton);
	if (!Sequence)
	{
		return true;
	}
	McpAnimationHandlers::SetAnimSequenceFrames(Sequence, FMath::Max(1, Take.Frames - 1), McpAnimationHandlers::McpFrameRateOf(FrameRate));
	WriteTake(*Sequence, Take, Rig);
	FLimits Limits = Request.Limits();
	Limits.MouthCurves = {Options.Jaw};
	const TArray<FString> Morphs = Rig ? MorphNames(*Rig) : TArray<FString>();
	const TSet<FString> Targets(Morphs);
	const TSharedPtr<FJsonObject> Result = Verify(Take, &Voice, Morphs.IsEmpty() ? nullptr : &Targets, Limits);
	Result->SetStringField(TEXT("soundPath"), Sound->GetPathName());
	return Request.Answer(*Sequence, Take, Result, FString::Printf(TEXT("Made lip-sync for %s in "), *Sound->GetName()), true);
}
} // namespace McpFacial
