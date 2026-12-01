// Copyright (c) 2025 EngineWire Contributors
//
// test_corrections' lag compensation measure: a server that checks a hit at its own present misses what the shooter saw,
// since a client shows other actors behind the server (the one-way latency plus its interpolation). Lag compensation
// rewinds the target to the shooter's view time; FitViewDelay finds that time from the recorded server history and the
// client's view, the way the rewind would be tuned.

#include "LagComp/McpLagComp.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

#include "Algo/BinarySearch.h"

namespace McpLagComp
{
namespace
{
// The server's position at At, linearly between recorded frames; false outside the history.
bool ServerAt(const TArray<FTimedPos>& Server, double At, FVector& Out)
{
	if (Server.Num() < 2 || At < Server[0].At || At > Server.Last().At)
	{
		return false;
	}
	const int32 Upper = FMath::Clamp(Algo::LowerBoundBy(Server, At, &FTimedPos::At), 1, Server.Num() - 1);
	const FTimedPos& A = Server[Upper - 1];
	const FTimedPos& B = Server[Upper];
	const double Span = B.At - A.At;
	Out = Span > UE_SMALL_NUMBER ? FMath::Lerp(A.Pos, B.Pos, (At - A.At) / Span) : B.Pos;
	return true;
}

// Mean distance between what the client showed and the server Delay seconds earlier, over the samples the history covers.
double MeanError(const TArray<FTimedPos>& Server, const TArray<FTimedPos>& Client, double Delay, int32& Matched)
{
	double Sum = 0.0;
	Matched = 0;
	for (const FTimedPos& Seen : Client)
	{
		FVector Was;
		if (ServerAt(Server, Seen.At - Delay, Was))
		{
			Sum += FVector::Dist(Seen.Pos, Was);
			++Matched;
		}
	}
	return Matched > 0 ? Sum / Matched : TNumericLimits<double>::Max();
}
} // namespace

void FitViewDelay(const TArray<FTimedPos>& Server, const TArray<FTimedPos>& Client, double MaxDelayS, FCorrectionTrack& Track)
{
	int32 Matched = 0;
	const double Now = MeanError(Server, Client, 0.0, Matched);
	if (Matched < 10)
	{
		return;
	}
	// A coarse scan (2 ms) for the basin, then golden-section search inside it: the error is unimodal near the true delay.
	double Best = 0.0, BestError = Now;
	for (double Delay = 0.002; Delay <= MaxDelayS; Delay += 0.002)
	{
		const double Error = MeanError(Server, Client, Delay, Matched);
		if (Matched >= 10 && Error < BestError)
		{
			Best = Delay;
			BestError = Error;
		}
	}
	const double Phi = 0.5 * (FMath::Sqrt(5.0) - 1.0);
	double Low = FMath::Max(0.0, Best - 0.002), High = FMath::Min(MaxDelayS, Best + 0.002);
	for (int32 Step = 0; Step < 24; ++Step)
	{
		const double Left = High - Phi * (High - Low), Right = Low + Phi * (High - Low);
		int32 MatchedLeft = 0, MatchedRight = 0;
		const double ErrorLeft = MeanError(Server, Client, Left, MatchedLeft), ErrorRight = MeanError(Server, Client, Right, MatchedRight);
		(ErrorLeft < ErrorRight ? High : Low) = ErrorLeft < ErrorRight ? Right : Left;
	}
	const double Refined = 0.5 * (Low + High);
	const double RefinedError = MeanError(Server, Client, Refined, Matched);
	if (Matched >= 10 && RefinedError < BestError)
	{
		Best = Refined;
		BestError = RefinedError;
	}
	Track.ViewDelayMs = Best * 1000.0;
	Track.ViewErrorNowCm = Now;
	Track.ViewErrorRewoundCm = BestError;
	for (const FTimedPos& Each : Server)
	{
		Track.ViewTravelCm = FMath::Max(Track.ViewTravelCm, FVector::Dist(Each.Pos, Server[0].Pos));
	}
}
} // namespace McpLagComp
