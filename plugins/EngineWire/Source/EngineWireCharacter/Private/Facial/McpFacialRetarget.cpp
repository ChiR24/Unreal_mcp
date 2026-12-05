// Copyright (c) 2025 EngineWire Contributors
//
// retarget_facial_animation: a take moved onto another rig's curve names. Each source curve goes to the target the
// mapping names, else to the one target its name matches (equal, or one ending with the other once reduced to letters
// and digits, so jawOpen finds CTRL_expressions_jawOpen); the reply lists what mapped, what was left behind and which
// of the rig's targets nothing drives.

#include "Facial/McpFacialRequest.h"

namespace McpFacial
{
bool HandleRetargetFacialAnimation(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const FRequest Request{Bridge, RequestId, Payload, Socket};
	FTake Take;
	UAnimSequence* From = InPlay(Request) ? nullptr : Source(Request, Take);
	USkeletalMesh* Rig = nullptr;
	if (!From || !Request.Rig(Rig))
	{
		return true;
	}
	const FString SkeletonPath = GetJsonStringField(Payload, TEXT("skeletonPath"));
	USkeleton* Skeleton = Rig ? Rig->GetSkeleton() : SkeletonPath.IsEmpty() ? From->GetSkeleton() : Cast<USkeleton>(UEditorAssetLibrary::LoadAsset(SkeletonPath));
	if (!Skeleton)
	{
		return Request.Fail(FString::Printf(TEXT("No skeleton to retarget onto (meshPath, skeletonPath '%s')."), *SkeletonPath), TEXT("ASSET_NOT_FOUND"));
	}
	TArray<FString> Targets = Request.Strings(TEXT("targetCurves"));
	Targets.Append(Rig ? MorphNames(*Rig) : TArray<FString>());
	TArray<FMapping> Asked;
	for (const TSharedPtr<FJsonValue>& Entry : Payload->HasTypedField<EJson::Array>(TEXT("mapping")) ? Payload->GetArrayField(TEXT("mapping")) : TArray<TSharedPtr<FJsonValue>>())
	{
		const TSharedPtr<FJsonObject> Pair = Entry->AsObject();
		if (Pair)
		{
			Asked.Add({GetJsonStringField(Pair, TEXT("from")), GetJsonStringField(Pair, TEXT("to")), static_cast<float>(GetJsonNumberField(Pair, TEXT("scale"), 1.0))});
		}
	}
	TArray<FString> Sources;
	for (const FTrack& Track : Take.Tracks)
	{
		Sources.Add(Track.Name);
	}
	// With no target names, the curves keep theirs (only the asked pairs rename).
	TArray<FMapping> Mapping = AutoMap(Sources, Targets.IsEmpty() ? Sources : Targets, Asked);
	if (Mapping.IsEmpty())
	{
		return Request.Fail(TEXT("No curve maps onto the target: give mapping pairs or targetCurves."), TEXT("INVALID_ARGUMENT"));
	}
	const FTake Moved = Retarget(Take, Mapping);
	UAnimSequence* Sequence = Request.Output(From->GetPackage()->GetName() + TEXT("_Retarget"), nullptr, Skeleton);
	if (!Sequence)
	{
		return true;
	}
	McpAnimationHandlers::SetAnimSequenceFrames(Sequence, FMath::Max(1, Moved.Frames - 1), McpAnimationHandlers::McpFrameRateOf(Moved.FrameRate));
	WriteTake(*Sequence, Moved, Rig);
	TSet<FString> TargetSet(Targets);
	const TSharedPtr<FJsonObject> Result = Verify(Moved, nullptr, Targets.IsEmpty() ? nullptr : &TargetSet, Request.Limits());
	TArray<TSharedPtr<FJsonValue>> Mapped, Unmapped, Undriven;
	for (const FMapping& Pair : Mapping)
	{
		const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("from"), Pair.From);
		Row->SetStringField(TEXT("to"), Pair.To);
		Row->SetNumberField(TEXT("scale"), Pair.Scale);
		Mapped.Add(MakeShared<FJsonValueObject>(Row));
	}
	for (const FString& Name : Sources)
	{
		if (!Mapping.ContainsByPredicate([&Name](const FMapping& Pair) { return Pair.From == Name; }))
		{
			Unmapped.Add(MakeShared<FJsonValueString>(Name));
		}
	}
	for (const FString& Name : Targets)
	{
		if (!Mapping.ContainsByPredicate([&Name](const FMapping& Pair) { return Pair.To == Name; }))
		{
			Undriven.Add(MakeShared<FJsonValueString>(Name));
		}
	}
	Result->SetArrayField(TEXT("mapped"), Mapped);
	Result->SetArrayField(TEXT("unmappedSources"), Unmapped);
	Result->SetArrayField(TEXT("undrivenTargets"), Undriven);
	return Request.Answer(*Sequence, Moved, Result, FString::Printf(TEXT("Retargeted %s into "), *From->GetName()), true);
}

} // namespace McpFacial
