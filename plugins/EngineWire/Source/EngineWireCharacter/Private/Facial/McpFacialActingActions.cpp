// Copyright (c) 2025 EngineWire Contributors
//
// animation_physics bake_facial_layers: a phoneme timeline, expression layers and blinks baked into a facial take
// (BakeActing), its curves moved onto the rig's own names, written as a sequence and checked: the facial checks every
// take gets (spikes, range, dropouts, and against the voice line when given), closure of every bilabial, and how far
// the co-articulation carries.

#include "Facial/McpFacialActing.h"
#include "Facial/McpFacialRequest.h"
#include "McpCharJson.h"

namespace McpFacial
{
void MeasureActing(const TArray<FSegment>& Segments, const TArray<int32>& Viseme, const TArray<FViseme>& Visemes, const FTake& Take, FActingReport& Report)
{
	auto Track = [&](const TCHAR* Name) { return Take.Tracks.FindByPredicate([Name](const FTrack& T) { return T.Name == Name; }); };
	auto At = [&](const FTrack& T, double Time) { return T.Values[FMath::Clamp(FMath::RoundToInt(Time * Take.FrameRate), 0, Take.Frames - 1)]; };
	const FTrack* Pucker = Track(TEXT("mouthPucker"));
	double Share = 0.0;
	for (int32 S = 0; S < Segments.Num(); ++S)
	{
		const FViseme& V = Visemes[Viseme[S]];
		const double Centre = 0.5 * (Segments[S].Start + Segments[S].End);
		if (Segments[S].End - Segments[S].Start >= 0.08)
		{
			for (const TPair<FString, float>& T : V.Target)
			{
				if (const FTrack* Tr = Track(*T.Key))
				{
					++Report.Targets;
					Report.Reached += FMath::Abs(At(*Tr, Centre) - T.Value) <= 0.25f;
				}
			}
		}
		// A rounded vowel after a segment that leaves the lips free: how much of its rounding that segment already has.
		const float* Round = V.Target.Find(TEXT("mouthPucker"));
		if (!Pucker || !Round || *Round < 0.5f || S == 0 || Visemes[Viseme[S - 1]].Target.Contains(TEXT("mouthPucker"))) continue;
		float Peak = 0.f;
		for (double T = Segments[S].Start; T <= Segments[S].End; T += 1.0 / Take.FrameRate) Peak = FMath::Max(Peak, At(*Pucker, T));
		if (Peak <= 0.f) continue;
		++Report.Rounded;
		Share += At(*Pucker, 0.5 * (Segments[S - 1].Start + Segments[S - 1].End)) / Peak;
	}
	Report.Anticipation = Report.Rounded ? Share / Report.Rounded : 0.0;
}

bool HandleBakeFacialLayers(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const FRequest Request{Bridge, RequestId, Payload, Socket};
	USkeletalMesh* Rig = nullptr;
	if (InPlay(Request) || !Request.Rig(Rig)) return true;
	USkeleton* Skeleton = Rig ? Rig->GetSkeleton() : Cast<USkeleton>(UEditorAssetLibrary::LoadAsset(GetJsonStringField(Payload, TEXT("skeletonPath"))));
	if (!Skeleton) return Request.Fail(TEXT("No skeleton: give meshPath or skeletonPath."), TEXT("ASSET_NOT_FOUND"));
	TArray<FViseme> Visemes = DefaultVisemes();
	TArray<FSegment> Segments;
	TArray<int32> Viseme;
	double Seconds = 0.0;
	for (const TSharedPtr<FJsonValue>& V : Payload->HasTypedField<EJson::Array>(TEXT("phonemes")) ? Payload->GetArrayField(TEXT("phonemes")) : TArray<TSharedPtr<FJsonValue>>())
	{
		const TSharedPtr<FJsonObject> O = V->AsObject();
		FSegment S{GetJsonStringField(O, TEXT("phoneme")), GetJsonNumberField(O, TEXT("start"), 0.0), GetJsonNumberField(O, TEXT("end"), 0.0)};
		const int32 I = VisemeOf(Visemes, S.Phoneme);
		if (I == INDEX_NONE) return Request.Fail(FString::Printf(TEXT("phonemes: '%s' is neither an ARPAbet phoneme nor a viseme (sil PP FF TH DD kk CH SS nn RR aa E ih oh ou)."), *S.Phoneme), TEXT("INVALID_ARGUMENT"));
		if (S.End <= S.Start || (Segments.Num() && S.Start < Segments.Last().Start)) return Request.Fail(FString::Printf(TEXT("phonemes: '%s' at %.3f-%.3f s must end after it starts and start no earlier than the one before."), *S.Phoneme, S.Start, S.End), TEXT("INVALID_ARGUMENT"));
		Segments.Add(S);
		Viseme.Add(I);
		Seconds = FMath::Max(Seconds, S.End);
	}
	if (Segments.IsEmpty()) return Request.Fail(TEXT("phonemes: give the timed segments [{phoneme, start, end}] (a forced aligner's output)."), TEXT("MISSING_PARAMETER"));
	TArray<FLayer> Layers;
	for (const TSharedPtr<FJsonValue>& V : Payload->HasTypedField<EJson::Array>(TEXT("layers")) ? Payload->GetArrayField(TEXT("layers")) : TArray<TSharedPtr<FJsonValue>>())
	{
		const TSharedPtr<FJsonObject> O = V->AsObject();
		FLayer L;
		const TSharedPtr<FJsonObject>* Curves = nullptr;
		if (O->TryGetObjectField(TEXT("curves"), Curves)) for (const auto& C : (*Curves)->Values) L.Curves.Add(FString(*C.Key), float(C.Value->AsNumber()));
		L.Start = GetJsonNumberField(O, TEXT("start"), 0.0);
		L.End = GetJsonNumberField(O, TEXT("end"), Seconds);
		L.BlendIn = GetJsonNumberField(O, TEXT("blendIn"), L.BlendIn);
		L.BlendOut = GetJsonNumberField(O, TEXT("blendOut"), L.BlendOut);
		L.Weight = GetJsonNumberField(O, TEXT("weight"), L.Weight);
		Layers.Add(L);
		Seconds = FMath::Max(Seconds, L.End);
	}
	FActing Options;
	Options.FrameRate = FMath::Clamp(GetJsonNumberField(Payload, TEXT("frameRate"), Options.FrameRate), 10.0, 240.0);
	Options.Weak = FMath::Clamp(GetJsonNumberField(Payload, TEXT("weakDominance"), Options.Weak), 0.0, 1.0);
	Options.bEnforceClosure = GetJsonBoolField(Payload, TEXT("enforceClosure"), true);
	Options.BlinksPerMinute = FMath::Clamp(int32(GetJsonNumberField(Payload, TEXT("blinksPerMinute"), Options.BlinksPerMinute)), 0, 60);
	Options.Seed = int32(GetJsonNumberField(Payload, TEXT("seed"), Options.Seed));
	FActingReport Report;
	FTake Take = BakeActing(Segments, Viseme, Visemes, Layers, Seconds + 0.3, Options, Report);
	// Onto the rig's own names (ARKit names matched as retarget_facial_animation matches them); unmatched ones kept.
	TArray<FString> Unmatched;
	FString Mouth = TEXT("jawOpen");
	const TArray<FString> Morphs = Rig ? MorphNames(*Rig) : TArray<FString>();
	if (Morphs.Num())
	{
		TArray<FString> Names;
		for (const FTrack& T : Take.Tracks) Names.Add(T.Name);
		const TArray<FMapping> Map = AutoMap(Names, Morphs, {});
		for (FTrack& T : Take.Tracks)
		{
			const FMapping* M = Map.FindByPredicate([&](const FMapping& X) { return X.From == T.Name; });
			if (M && T.Name == Mouth) Mouth = M->To;
			if (M) T.Name = M->To;
			else Unmatched.Add(T.Name);
		}
	}
	UAnimSequence* Sequence = Request.Output(Skeleton->GetPackage()->GetName() + TEXT("_Acting"), nullptr, Skeleton);
	if (!Sequence) return true;
	McpAnimationHandlers::SetAnimSequenceFrames(Sequence, FMath::Max(1, Take.Frames - 1), FMath::RoundToInt(Options.FrameRate));
	WriteTake(*Sequence, Take, Rig);
	FVoice Voice;
	bool bVoice = false;
	if (!Request.Voice(Take.FrameRate, Take.Frames, Voice, bVoice)) return true;
	FLimits Limits = Request.Limits();
	if (Limits.MouthCurves.IsEmpty()) Limits.MouthCurves = {Mouth};
	const TSet<FString> Targets(Morphs);
	const TSharedPtr<FJsonObject> Checks = Verify(Take, bVoice ? &Voice : nullptr, Morphs.IsEmpty() ? nullptr : &Targets, Limits);
	const TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetObjectField(TEXT("checks"), Checks);
	Result->SetNumberField(TEXT("segments"), Segments.Num());
	Result->SetNumberField(TEXT("bilabials"), Report.Bilabials);
	Result->SetNumberField(TEXT("closed"), Report.Closed);
	Result->SetNumberField(TEXT("closureBoosts"), Report.Boosted);
	Result->SetNumberField(TEXT("targetsReached"), Report.Targets ? double(Report.Reached) / Report.Targets : 1.0);
	Result->SetNumberField(TEXT("roundedVowels"), Report.Rounded);
	Result->SetNumberField(TEXT("anticipation"), Report.Anticipation);
	Result->SetNumberField(TEXT("blinks"), Report.Blinks);
	TArray<TSharedPtr<FJsonValue>> Left;
	for (const FString& U : Unmatched) Left.Add(MakeShared<FJsonValueString>(U));
	Result->SetArrayField(TEXT("unmatchedCurves"), Left);
	TSharedPtr<FJsonObject> Rules = MakeShared<FJsonObject>();
	const bool bChecks = Checks->GetStringField(TEXT("verdict")) == TEXT("ok");
	Rules->SetObjectField(TEXT("take"), McpCharJson::Rule(1, !bChecks, FString::Printf(TEXT("the take %s the facial checks (spikes, range, dropouts%s)"), bChecks ? TEXT("passes") : TEXT("fails"), bVoice ? TEXT(", lag behind the voice") : TEXT(""))));
	Rules->SetObjectField(TEXT("closure"), McpCharJson::Rule(Report.Bilabials, Report.Bilabials - Report.Closed, FString::Printf(TEXT("%d of %d bilabials (p b m) never close the lips to %.0f%% of their target"), Report.Bilabials - Report.Closed, Report.Bilabials, 100.0 * Options.CloseShare)));
	Result->SetObjectField(TEXT("rules"), Rules);
	Result->SetStringField(TEXT("verdict"), bChecks && Report.Closed == Report.Bilabials ? TEXT("pass") : TEXT("fail"));
	return Request.Answer(*Sequence, Take, Result, TEXT("Baked facial acting into "), GetJsonBoolField(Payload, TEXT("save"), true));
}
} // namespace McpFacial
