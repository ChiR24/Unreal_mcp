// Copyright (c) 2025 EngineWire Contributors
//
// The edits on a facial take. Cleaning bridges dropouts from the frame before to the frame after, takes each spike
// back to its neighbours' mean, clamps the weights and smooths with a One Euro filter (Casiez et al., CHI 2012: a
// low-pass whose cutoff opens with speed, so slow drift is stilled and fast motion kept) run forward and backward and
// averaged, which adds no lag; it can also slide the take in time to meet its voice. Retargeting renames and scales
// curves onto another rig's names. Lip-sync hears a voice line a frame at a time and opens the jaw with its loudness,
// smoothed as a clean smooths.

#include "Facial/McpFacial.h"

#include "Dom/JsonObject.h"

namespace McpFacial
{
namespace
{
TArray<float> OneEuro(const TArray<float>& In, double Rate, double MinCutoff, double Beta, bool bBackward)
{
	const double Step = 1.0 / FMath::Max(1.0, Rate);
	const auto Alpha = [Step](double Cutoff) { return 1.0 / (1.0 + 1.0 / (2.0 * PI * Cutoff * Step)); };
	TArray<float> Out = In;
	const int32 Count = In.Num();
	if (Count < 2)
	{
		return Out;
	}
	const auto At = [bBackward, Count](int32 Index) { return bBackward ? Count - 1 - Index : Index; };
	double Value = In[At(0)], Speed = 0.0, Previous = In[At(0)];
	for (int32 Index = 1; Index < Count; ++Index)
	{
		const double Raw = In[At(Index)];
		Speed += Alpha(1.0) * ((Raw - Previous) / Step - Speed);
		Value += Alpha(MinCutoff + Beta * FMath::Abs(Speed)) * (Raw - Value);
		Out[At(Index)] = static_cast<float>(Value);
		Previous = Raw;
	}
	return Out;
}
} // namespace

TSharedPtr<FJsonObject> Clean(FTake& Take, const FCleaning& Cleaning, const FLimits& Limits)
{
	int32 Bridged = 0, Despiked = 0, Clamped = 0;
	if (Cleaning.bFillDropouts)
	{
		for (const TPair<int32, int32>& Range : Dropouts(Take, Limits))
		{
			const int32 Before = Range.Key - 1, After = FMath::Min(Range.Value + 1, Take.Frames - 1);
			for (FTrack& Track : Take.Tracks)
			{
				const float From = Track.Values[FMath::Max(Before, 0)], To = Track.Values[After];
				for (int32 Frame = Range.Key; Frame <= Range.Value; ++Frame)
				{
					Track.Values[Frame] = FMath::Lerp(From, To, static_cast<float>(Frame - Before) / FMath::Max(1, After - Before));
				}
			}
			Bridged += Range.Value - Range.Key + 1;
		}
	}
	for (FTrack& Track : Take.Tracks)
	{
		for (int32 Pass = 0; Cleaning.bDespike && Pass < 4; ++Pass)
		{
			const TArray<int32> Found = Spikes(Track.Values, Limits.SpikeJump);
			for (const int32 Frame : Found)
			{
				Track.Values[Frame] = 0.5f * (Track.Values[Frame - 1] + Track.Values[Frame + 1]);
			}
			Despiked += Found.Num();
			if (Found.IsEmpty())
			{
				break;
			}
		}
		for (float& Value : Track.Values)
		{
			const float Kept = FMath::Clamp(Value, Limits.Min, Limits.Max);
			Clamped += Cleaning.bClamp && Kept != Value ? 1 : 0;
			Value = Cleaning.bClamp ? Kept : Value;
		}
		if (Cleaning.bSmooth)
		{
			const TArray<float> Forward = OneEuro(Track.Values, Take.FrameRate, Cleaning.MinCutoffHz, Cleaning.Beta, false);
			const TArray<float> Backward = OneEuro(Track.Values, Take.FrameRate, Cleaning.MinCutoffHz, Cleaning.Beta, true);
			for (int32 Frame = 0; Frame < Track.Values.Num(); ++Frame)
			{
				Track.Values[Frame] = 0.5f * (Forward[Frame] + Backward[Frame]);
			}
		}
		if (Cleaning.ShiftFrames != 0)
		{
			const TArray<float> Was = Track.Values;
			for (int32 Frame = 0; Frame < Was.Num(); ++Frame)
			{
				Track.Values[Frame] = Was[FMath::Clamp(Frame + Cleaning.ShiftFrames, 0, Was.Num() - 1)];
			}
		}
	}
	const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetNumberField(TEXT("dropoutFrames"), Bridged);
	Out->SetNumberField(TEXT("spikes"), Despiked);
	Out->SetNumberField(TEXT("clamped"), Clamped);
	Out->SetBoolField(TEXT("smoothed"), Cleaning.bSmooth);
	// Each frame takes the value ShiftFrames after it, so the curves move ShiftFrames earlier: positive is later, as shiftMs.
	Out->SetNumberField(TEXT("shiftedMs"), FMath::RoundToDouble(-1000.0 * Cleaning.ShiftFrames / FMath::Max(1.0, Take.FrameRate)));
	return Out;
}

FString Normalized(const FString& Name)
{
	FString Out;
	for (const TCHAR Char : Name)
	{
		if (FChar::IsAlnum(Char))
		{
			Out.AppendChar(FChar::ToLower(Char));
		}
	}
	return Out;
}

TArray<FMapping> AutoMap(const TArray<FString>& Sources, const TArray<FString>& Targets, const TArray<FMapping>& Asked)
{
	TArray<FMapping> Out;
	for (const FString& Source : Sources)
	{
		if (const FMapping* Pair = Asked.FindByPredicate([&Source](const FMapping& Each) { return Each.From == Source; }))
		{
			Out.Add(*Pair);
			continue;
		}
		const FString Name = Normalized(Source);
		TArray<FString> Found = Targets.FilterByPredicate([&Name](const FString& Target) { return Normalized(Target) == Name; });
		if (Found.IsEmpty() && Name.Len() >= 3)
		{
			Found = Targets.FilterByPredicate([&Name](const FString& Target)
			{
				const FString Other = Normalized(Target);
				return Other.Len() >= 3 && (Other.EndsWith(Name) || Name.EndsWith(Other));
			});
		}
		if (Found.Num() == 1)
		{
			Out.Add({Source, Found[0], 1.f});
		}
	}
	return Out;
}

FTake Retarget(const FTake& Take, const TArray<FMapping>& Mapping)
{
	FTake Out;
	Out.FrameRate = Take.FrameRate;
	Out.Frames = Take.Frames;
	for (const FMapping& Pair : Mapping)
	{
		const FTrack* Source = Take.Tracks.FindByPredicate([&Pair](const FTrack& Each) { return Each.Name == Pair.From; });
		if (!Source || Out.Tracks.ContainsByPredicate([&Pair](const FTrack& Each) { return Each.Name == Pair.To; }))
		{
			continue;
		}
		FTrack& Track = Out.Tracks.Add_GetRef({Pair.To, Source->Values});
		for (float& Value : Track.Values)
		{
			Value *= Pair.Scale;
		}
	}
	return Out;
}

FVoice Listen(const TArray<int16>& Samples, int32 Channels, int32 SampleRate, double FrameRate, int32 Frames)
{
	FVoice Out;
	Out.Loudness.Init(0.f, Frames);
	Out.Crossings.Init(0.f, Frames);
	const int32 Count = Channels > 0 ? Samples.Num() / Channels : 0;
	float Loudest = 0.f, MostCrossings = 0.f;
	for (int32 Frame = 0; Frame < Frames && Count > 0; ++Frame)
	{
		// In 64 bits: Frame * SampleRate passes int32 on a long voice at a high frame rate (240 fps at 48 kHz past 186 s).
		const int32 From = static_cast<int32>(FMath::Min<int64>(Count, FMath::FloorToInt64(static_cast<double>(Frame) * SampleRate / FrameRate)));
		const int32 To = static_cast<int32>(FMath::Min<int64>(Count, FMath::FloorToInt64(static_cast<double>(Frame + 1) * SampleRate / FrameRate)));
		double Power = 0.0;
		int32 Crossed = 0;
		float Last = 0.f;
		for (int32 Sample = From; Sample < To; ++Sample)
		{
			float Mixed = 0.f;
			for (int32 Channel = 0; Channel < Channels; ++Channel)
			{
				Mixed += Samples[Sample * Channels + Channel] / 32768.f;
			}
			Mixed /= Channels;
			Power += Mixed * Mixed;
			Crossed += Sample > From && (Mixed >= 0.f) != (Last >= 0.f) ? 1 : 0;
			Last = Mixed;
		}
		Out.Loudness[Frame] = To > From ? FMath::Sqrt(static_cast<float>(Power / (To - From))) : 0.f;
		Out.Crossings[Frame] = To > From ? static_cast<float>(Crossed) / (To - From) : 0.f;
		Loudest = FMath::Max(Loudest, Out.Loudness[Frame]);
		MostCrossings = FMath::Max(MostCrossings, Out.Crossings[Frame]);
	}
	for (int32 Frame = 0; Frame < Frames; ++Frame)
	{
		Out.Loudness[Frame] = Loudest > 0.f ? Out.Loudness[Frame] / Loudest : 0.f;
		Out.Crossings[Frame] = MostCrossings > 0.f ? Out.Crossings[Frame] / MostCrossings : 0.f;
	}
	return Out;
}

FTake LipSync(const FVoice& Voice, double FrameRate, const FLipSync& Options)
{
	FTake Out;
	Out.FrameRate = FrameRate;
	Out.Frames = Voice.Loudness.Num();
	FTrack Jaw{Options.Jaw}, Funnel{Options.Funnel};
	const int32 Lead = FMath::RoundToInt(Options.LeadMs * FrameRate / 1000.0);
	const float Attack = 1.f - FMath::Exp(-1000.f / static_cast<float>(FMath::Max(1.0, Options.AttackMs) * FrameRate));
	const float Release = 1.f - FMath::Exp(-1000.f / static_cast<float>(FMath::Max(1.0, Options.ReleaseMs) * FrameRate));
	float Open = 0.f;
	for (int32 Frame = 0; Frame < Out.Frames; ++Frame)
	{
		const float Loud = (Voice.Loudness[Frame] - Options.Gate) / FMath::Max(1e-3f, 1.f - Options.Gate);
		const float Wanted = FMath::Clamp(Loud * Options.Gain, 0.f, 1.f);
		Open += (Wanted > Open ? Attack : Release) * (Wanted - Open);
		Jaw.Values.Add(Open);
		Funnel.Values.Add(Open * (1.f - Voice.Crossings[Frame]) * 0.8f);
	}
	Out.Tracks.Add(MoveTemp(Jaw));
	if (!Options.Funnel.IsEmpty())
	{
		Out.Tracks.Add(MoveTemp(Funnel));
	}
	// Speech's loudness flickers frame to frame; the zero-lag smoothing a clean uses keeps the mouth from buzzing.
	FCleaning Smoothing;
	Smoothing.bDespike = Smoothing.bFillDropouts = false;
	Clean(Out, Smoothing, FLimits());
	// The envelope and the smoothing leave the jaw a little late; it is put back on the voice, then ahead by the lead.
	double Correlation = 0.0;
	FCleaning Shift;
	Shift.bClamp = Shift.bDespike = Shift.bFillDropouts = Shift.bSmooth = false;
	Shift.ShiftFrames = Lag(Out.Tracks[0].Values, Voice.Loudness, FMath::CeilToInt(0.25 * FrameRate), Correlation) + Lead;
	Clean(Out, Shift, FLimits());
	return Out;
}
} // namespace McpFacial
