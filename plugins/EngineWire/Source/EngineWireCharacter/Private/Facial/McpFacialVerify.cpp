// Copyright (c) 2025 EngineWire Contributors
//
// verify_facial_animation: the checks on a facial take. A capture leaves one-frame spikes (a mis-tracked frame),
// dropouts (the solver lost the face: every curve falls to rest or holds, then jumps back) and weights outside their
// range; jitter (more frame-to-frame turning than motion) and mirrored curves that disagree are noted. Given the voice
// line, the mouth is lined up against its loudness by cross-correlation: a mouth late or early by more than maxLagMs
// reads as bad lip-sync, and one that does not follow the voice at all as a mismatch. Given a rig's names, curves it
// has no target for drive nothing.

#include "Facial/McpFacial.h"

#include "Foundation/BridgeHelpers/Responses/McpFindings.h"

namespace McpFacial
{
namespace
{
// How noise-like a curve is: mean |second difference| over mean |first difference| (about 0.1 for a smooth curve, 1.7
// for noise), and how big the noise is: the RMS of each value's distance from its neighbours' mean.
double Jitter(const TArray<float>& Values, double& OutResidual)
{
	double First = 0.0, Second = 0.0, Residual = 0.0;
	for (int32 Frame = 2; Frame < Values.Num(); ++Frame)
	{
		const double Bend = Values[Frame] - 2.0 * Values[Frame - 1] + Values[Frame - 2];
		First += FMath::Abs(Values[Frame] - Values[Frame - 1]);
		Second += FMath::Abs(Bend);
		Residual += 0.25 * Bend * Bend;
	}
	OutResidual = Values.Num() > 2 ? FMath::Sqrt(Residual / (Values.Num() - 2)) : 0.0;
	return First > 1e-6 ? Second / First : 0.0;
}

// The right-hand name of a left curve, or empty: each pair is looked at once, from its left.
FString Mirror(const FString& Name)
{
	static const TPair<const TCHAR*, const TCHAR*> Sides[] = {{TEXT("Left"), TEXT("Right")}, {TEXT("_L_"), TEXT("_R_")}, {TEXT("_l_"), TEXT("_r_")}};
	for (const TPair<const TCHAR*, const TCHAR*>& Side : Sides)
	{
		if (Name.Contains(Side.Key, ESearchCase::CaseSensitive))
		{
			return Name.Replace(Side.Key, Side.Value, ESearchCase::CaseSensitive);
		}
	}
	return Name.EndsWith(TEXT("_L"), ESearchCase::CaseSensitive) ? Name.LeftChop(2) + TEXT("_R") : Name.EndsWith(TEXT("_l"), ESearchCase::CaseSensitive) ? Name.LeftChop(2) + TEXT("_r") : FString();
}

FString Frames(const TPair<int32, int32>& Range)
{
	return Range.Key == Range.Value ? FString::Printf(TEXT("frame %d"), Range.Key) : FString::Printf(TEXT("frames %d-%d"), Range.Key, Range.Value);
}
} // namespace

TSharedPtr<FJsonObject> Verify(const FTake& Take, const FVoice* Voice, const TSet<FString>* Targets, const FLimits& Limits)
{
	using McpFindings::Finding;
	TArray<TSharedPtr<FJsonValue>> Problems, Notes, Rows;
	TArray<FString> SpikeAt, RangeAt, JitterAt, DeadAt, UnmappedAt, Asymmetric;
	int32 SpikeCount = 0, OutOfRange = 0;
	for (const FTrack& Track : Take.Tracks)
	{
		float Low = TNumericLimits<float>::Max(), High = TNumericLimits<float>::Lowest();
		double Sum = 0.0;
		for (const float Value : Track.Values)
		{
			Low = FMath::Min(Low, Value);
			High = FMath::Max(High, Value);
			Sum += Value;
		}
		const TArray<int32> Spiked = Spikes(Track.Values, Limits.SpikeJump);
		double Residual = 0.0;
		const double Jittered = Jitter(Track.Values, Residual);
		SpikeCount += Spiked.Num();
		for (const int32 Frame : Spiked)
		{
			SpikeAt.Add(FString::Printf(TEXT("%s at frame %d"), *Track.Name, Frame));
		}
		if (!Track.Values.IsEmpty() && (Low < Limits.Min - 0.01f || High > Limits.Max + 0.01f))
		{
			++OutOfRange;
			RangeAt.Add(FString::Printf(TEXT("%s: %.2f to %.2f"), *Track.Name, Low, High));
		}
		if (!Moves(Track))
		{
			DeadAt.Add(Track.Name);
		}
		else if (Jittered > 1.0 && Residual > 0.01)
		{
			JitterAt.Add(FString::Printf(TEXT("%s: jitter %.2f, noise %.3f"), *Track.Name, Jittered, Residual));
		}
		if (Targets && !Targets->Contains(Track.Name))
		{
			UnmappedAt.Add(Track.Name);
		}
		const FString Other = Mirror(Track.Name);
		const FTrack* Pair = Other.IsEmpty() ? nullptr : Take.Tracks.FindByPredicate([&Other](const FTrack& Each) { return Each.Name == Other; });
		if (Pair && Pair->Values.Num() == Track.Values.Num() && !Track.Values.IsEmpty())
		{
			double Gap = 0.0;
			for (int32 Frame = 0; Frame < Track.Values.Num(); ++Frame)
			{
				Gap += FMath::Abs(Track.Values[Frame] - Pair->Values[Frame]);
			}
			if (Gap / Track.Values.Num() > 0.2)
			{
				Asymmetric.Add(FString::Printf(TEXT("%s and %s differ by %.2f on average"), *Track.Name, *Other, Gap / Track.Values.Num()));
			}
		}
		const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("curve"), Track.Name);
		Row->SetNumberField(TEXT("min"), McpFindings::Round(Low, 0.001));
		Row->SetNumberField(TEXT("max"), McpFindings::Round(High, 0.001));
		Row->SetNumberField(TEXT("mean"), McpFindings::Round(Track.Values.IsEmpty() ? 0.0 : Sum / Track.Values.Num(), 0.001));
		Row->SetNumberField(TEXT("spikes"), Spiked.Num());
		Row->SetNumberField(TEXT("jitter"), McpFindings::Round(Jittered, 0.01));
		Row->SetNumberField(TEXT("noise"), McpFindings::Round(Residual, 0.001));
		Rows.Add(MakeShared<FJsonValueObject>(Row));
	}
	const TArray<TPair<int32, int32>> Lost = Dropouts(Take, Limits);
	TArray<FString> LostAt;
	int32 LostFrames = 0;
	for (const TPair<int32, int32>& Range : Lost)
	{
		LostAt.Add(Frames(Range));
		LostFrames += Range.Value - Range.Key + 1;
	}
	Finding(Problems, TEXT("no_curves"), Take.Tracks.IsEmpty() ? 1 : 0, TEXT("The animation has no curves: nothing moves the face."));
	Finding(Problems, TEXT("spikes"), SpikeCount, TEXT("One-frame spikes: a mis-tracked frame pops the face for a frame."), SpikeAt);
	Finding(Problems, TEXT("dropouts"), Lost.Num(), FString::Printf(TEXT("Tracking lost (%d frames): the face falls to rest or freezes, then jumps back."), LostFrames), LostAt);
	Finding(Problems, TEXT("out_of_range"), OutOfRange, FString::Printf(TEXT("Weights outside %.2f to %.2f: the shapes overdrive or invert."), Limits.Min, Limits.Max), RangeAt);
	Finding(Problems, TEXT("unmapped_curves"), UnmappedAt.Num(), TEXT("Curves the rig has no target for: they drive nothing on it."), UnmappedAt);
	Finding(Notes, TEXT("jittery_curves"), JitterAt.Num(), TEXT("Curves that turn more than they move (jitter over 1) by more than 0.01: capture noise shows as buzzing."), JitterAt);
	Finding(Notes, TEXT("dead_curves"), DeadAt.Num(), TEXT("Curves that never move."), DeadAt);
	Finding(Notes, TEXT("asymmetric_pairs"), Asymmetric.Num(), TEXT("Mirrored curves that disagree: fine for a smirk, a solver fault on blinks."), Asymmetric);

	const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	const TArray<int32> Mouth = MouthTracks(Take, Limits.MouthCurves);
	if (Voice && Mouth.IsEmpty())
	{
		Finding(Notes, TEXT("no_mouth_curve"), 1, TEXT("No curve opens the mouth (jawOpen, mouthOpen, or mouthCurves): lip-sync not checked."));
	}
	else if (Voice)
	{
		TArray<float> Opening;
		Opening.Init(0.f, Take.Frames);
		for (const int32 Index : Mouth)
		{
			for (int32 Frame = 0; Frame < Take.Frames && Frame < Take.Tracks[Index].Values.Num(); ++Frame)
			{
				Opening[Frame] = FMath::Max(Opening[Frame], Take.Tracks[Index].Values[Frame]);
			}
		}
		double Correlation = 0.0;
		const int32 Shift = Lag(Opening, Voice->Loudness, FMath::CeilToInt(Limits.SearchMs * Take.FrameRate / 1000.0), Correlation);
		const double LagMs = 1000.0 * Shift / Take.FrameRate;
		const bool bFollows = Correlation >= 0.3;
		Finding(Problems, TEXT("lipsync_mismatch"), bFollows ? 0 : 1, FString::Printf(TEXT("The mouth does not follow the voice (best correlation %.2f)."), Correlation));
		Finding(Problems, TEXT("lipsync_offset"), bFollows && FMath::Abs(LagMs) > Limits.MaxLagMs ? 1 : 0,
			FString::Printf(TEXT("The mouth runs %.0f ms %s the voice."), FMath::Abs(LagMs), LagMs > 0 ? TEXT("behind") : TEXT("ahead of")));
		const TSharedPtr<FJsonObject> Sync = MakeShared<FJsonObject>();
		Sync->SetStringField(TEXT("mouthCurve"), Take.Tracks[Mouth[0]].Name);
		Sync->SetNumberField(TEXT("lagMs"), McpFindings::Round(LagMs, 1.0));
		Sync->SetNumberField(TEXT("correlation"), McpFindings::Round(Correlation, 0.01));
		Out->SetObjectField(TEXT("lipSync"), Sync);
	}
	Out->SetStringField(TEXT("verdict"), Problems.IsEmpty() ? TEXT("ok") : TEXT("problems"));
	Out->SetArrayField(TEXT("problems"), Problems);
	Out->SetArrayField(TEXT("notes"), Notes);
	Out->SetNumberField(TEXT("frames"), Take.Frames);
	Out->SetNumberField(TEXT("frameRate"), Take.FrameRate);
	Out->SetNumberField(TEXT("curves"), Take.Tracks.Num());
	Out->SetArrayField(TEXT("rows"), Rows);
	return Out;
}
} // namespace McpFacial
