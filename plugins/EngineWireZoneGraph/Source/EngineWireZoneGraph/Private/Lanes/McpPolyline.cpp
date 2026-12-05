// Copyright (c) 2025 EngineWire Contributors
//
// Polyline pieces for road planning (McpPolyline.h).

#include "Lanes/McpPolyline.h"

#include "Algo/BinarySearch.h"
#include "Algo/Reverse.h"

namespace McpLanes::Polyline
{
TArray<double> Along(const TArray<FVector>& P)
{
	TArray<double> D;
	D.Add(0.0);
	for (int32 I = 1; I < P.Num(); ++I)
	{
		D.Add(D.Last() + FVector::Dist(P[I - 1], P[I]));
	}
	return D;
}

FVector Sample(const TArray<FVector>& P, const TArray<double>& D, double S)
{
	const int32 I = FMath::Clamp(Algo::UpperBound(D, S), 1, P.Num() - 1);
	const double Piece = D[I] - D[I - 1];
	return FMath::Lerp(P[I - 1], P[I], Piece > 0.0 ? FMath::Clamp((S - D[I - 1]) / Piece, 0.0, 1.0) : 0.0);
}

// The polyline from S0 to S1 (S1 < S0 runs through the end of a closed road, back from its start).
TArray<FVector> Slice(const TArray<FVector>& P, const TArray<double>& D, double S0, double S1)
{
	TArray<FVector> Out{Sample(P, D, S0)};
	const auto Run = [&](double From, double To)
	{
		for (int32 I = 0; I < P.Num(); ++I)
		{
			if (D[I] > From + 1.0 && D[I] < To - 1.0)
			{
				Out.Add(P[I]);
			}
		}
	};
	if (S1 > S0)
	{
		Run(S0, S1);
	}
	else
	{
		Run(S0, D.Last() + 2.0);
		Run(-2.0, S1);
	}
	Out.Add(Sample(P, D, S1));
	return Out;
}

double Nearest(const TArray<FVector>& P, const TArray<double>& D, const FVector& X, double& S)
{
	double Best = TNumericLimits<double>::Max();
	for (int32 I = 1; I < P.Num(); ++I)
	{
		const FVector On = FMath::ClosestPointOnSegment(X, P[I - 1], P[I]);
		const double Gap = FVector::Dist(On, X);
		if (Gap < Best)
		{
			Best = Gap;
			S = D[I - 1] + FVector::Dist(P[I - 1], On);
		}
	}
	return Best;
}

// The way into a node from a piece's end there.
FVector Inward(const TArray<FVector>& P, bool bAtEnd)
{
	const FVector& End = bAtEnd ? P.Last() : P[0];
	for (int32 K = 1; K < P.Num(); ++K)
	{
		const FVector& Back = bAtEnd ? P[P.Num() - 1 - K] : P[K];
		if (FVector::Dist(Back, End) > 1.0)
		{
			return (End - Back).GetSafeNormal();
		}
	}
	return FVector::ForwardVector;
}

// The piece cut back from its end at a node until it stands Trim from the node.
void Trim(TArray<FVector>& P, bool bAtEnd, const FVector& Node, double TrimCm)
{
	if (!bAtEnd)
	{
		Algo::Reverse(P);
	}
	while (P.Num() > 2 && FVector::Dist(P[P.Num() - 2], Node) < TrimCm)
	{
		P.Pop();
	}
	const FVector A = P[P.Num() - 2], B = P.Last();
	// Along A..B, the point TrimCm from the node (solved on the segment; A is at least that far).
	double Lo = 0.0, Hi = 1.0;
	for (int32 Step = 0; Step < 40; ++Step)
	{
		const double Mid = (Lo + Hi) * 0.5;
		(FVector::Dist(FMath::Lerp(A, B, Mid), Node) >= TrimCm ? Lo : Hi) = Mid;
	}
	P.Last() = FMath::Lerp(A, B, Lo);
	if (P.Num() > 2 && FVector::Dist(P.Last(), A) < 1.0)
	{
		P.Pop();
	}
	if (!bAtEnd)
	{
		Algo::Reverse(P);
	}
}
} // namespace McpLanes::Polyline
