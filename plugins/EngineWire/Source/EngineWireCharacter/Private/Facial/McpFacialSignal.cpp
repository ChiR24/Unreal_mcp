// Copyright (c) 2025 EngineWire Contributors
//
// The signal side of the facial checks: spikes (a frame that leaves its neighbours by a jump and comes back), dropouts
// (runs where every moving curve sits at zero or holds still, ended by a jump: the solver lost the face and found it
// again), the curves that open the mouth, and how far the mouth runs from the voice, by normalized cross-correlation.

#include "Facial/McpFacial.h"

namespace McpFacial
{
namespace
{
constexpr float Still = 1e-6f;
} // namespace

bool Moves(const FTrack& Track)
{
	float Low = TNumericLimits<float>::Max(), High = TNumericLimits<float>::Lowest();
	for (const float Value : Track.Values)
	{
		Low = FMath::Min(Low, Value);
		High = FMath::Max(High, Value);
	}
	return High - Low > 1e-3f;
}

TArray<int32> Spikes(const TArray<float>& Values, float Jump)
{
	TArray<int32> Out;
	for (int32 Frame = 1; Frame + 1 < Values.Num(); ++Frame)
	{
		const float Away = Values[Frame] - Values[Frame - 1], Back = Values[Frame] - Values[Frame + 1];
		if (FMath::Abs(Away) >= Jump && FMath::Abs(Back) >= Jump && Away * Back > 0.f)
		{
			Out.Add(Frame);
		}
	}
	return Out;
}

TArray<TPair<int32, int32>> Dropouts(const FTake& Take, const FLimits& Limits)
{
	TArray<const FTrack*> Live;
	for (const FTrack& Track : Take.Tracks)
	{
		if (Moves(Track))
		{
			Live.Add(&Track);
		}
	}
	TArray<TPair<int32, int32>> Out;
	const auto Lost = [&Live](int32 Frame, bool bZero)
	{
		for (const FTrack* Track : Live)
		{
			if (bZero ? FMath::Abs(Track->Values[Frame]) > Still : FMath::Abs(Track->Values[Frame] - Track->Values[Frame - 1]) > Still)
			{
				return false;
			}
		}
		return true;
	};
	const auto Jumps = [&Live, &Limits](int32 From, int32 To)
	{
		for (const FTrack* Track : Live)
		{
			if (FMath::Abs(Track->Values[To] - Track->Values[From]) >= Limits.SpikeJump)
			{
				return true;
			}
		}
		return false;
	};
	for (const bool bZero : {true, false})
	{
		for (int32 First = 1; !Live.IsEmpty() && First < Take.Frames - 1; ++First)
		{
			int32 Last = First;
			while (Last < Take.Frames - 1 && Lost(Last, bZero))
			{
				++Last;
			}
			// Held frames count from the one before the hold; zeroed ones from the first at rest.
			const int32 Start = bZero ? First : First - 1, End = Last - 1;
			if (End - Start + 1 >= Limits.DropoutFrames && Last < Take.Frames && Jumps(End, Last)
				&& !Out.ContainsByPredicate([Start, End](const TPair<int32, int32>& Range) { return Range.Key <= End && Start <= Range.Value; }))
			{
				Out.Emplace(Start, End);
			}
			First = FMath::Max(First, Last);
		}
	}
	Out.Sort([](const TPair<int32, int32>& A, const TPair<int32, int32>& B) { return A.Key < B.Key; });
	return Out;
}

TArray<int32> MouthTracks(const FTake& Take, const TArray<FString>& Asked)
{
	TArray<int32> Out;
	for (int32 Index = 0; Index < Take.Tracks.Num(); ++Index)
	{
		const FString Name = Normalized(Take.Tracks[Index].Name);
		const bool bAsked = Asked.ContainsByPredicate([&Take, Index](const FString& Each) { return Each.Equals(Take.Tracks[Index].Name, ESearchCase::IgnoreCase); });
		if (Asked.IsEmpty() ? Name.EndsWith(TEXT("jawopen")) || Name.EndsWith(TEXT("mouthopen")) : bAsked)
		{
			Out.Add(Index);
		}
	}
	return Out;
}

int32 Lag(const TArray<float>& Mouth, const TArray<float>& Loudness, int32 MaxFrames, double& OutCorrelation)
{
	const int32 Count = FMath::Min(Mouth.Num(), Loudness.Num());
	int32 Best = 0;
	OutCorrelation = -1.0;
	for (int32 Shift = -MaxFrames; Shift <= MaxFrames; ++Shift)
	{
		// Mouth[t] against Loudness[t - Shift], over the frames both have; at least half the take must overlap.
		const int32 From = FMath::Max(0, Shift), To = FMath::Min(Count, Count + Shift);
		if (To - From < Count / 2 || To - From < 3)
		{
			continue;
		}
		double MeanA = 0.0, MeanB = 0.0;
		for (int32 Frame = From; Frame < To; ++Frame)
		{
			MeanA += Mouth[Frame];
			MeanB += Loudness[Frame - Shift];
		}
		MeanA /= To - From;
		MeanB /= To - From;
		double Cross = 0.0, VarA = 0.0, VarB = 0.0;
		for (int32 Frame = From; Frame < To; ++Frame)
		{
			const double A = Mouth[Frame] - MeanA, B = Loudness[Frame - Shift] - MeanB;
			Cross += A * B;
			VarA += A * A;
			VarB += B * B;
		}
		const double Correlation = VarA > 1e-9 && VarB > 1e-9 ? Cross / FMath::Sqrt(VarA * VarB) : 0.0;
		if (Correlation > OutCorrelation + 1e-9 || (FMath::IsNearlyEqual(Correlation, OutCorrelation, 1e-9) && FMath::Abs(Shift) < FMath::Abs(Best)))
		{
			OutCorrelation = Correlation;
			Best = Shift;
		}
	}
	return Best;
}

} // namespace McpFacial
