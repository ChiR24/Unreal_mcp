// Copyright (c) 2025 EngineWire Contributors
//
// The lane graph's pure parts: lengths, components, the tightest turn, crossings and conflicts, and the problem rows
// the lane and agent checks report.

#include "Lanes/McpLanes.h"

namespace McpLanes
{
FVector FLane::Middle() const
{
	return At(Length * 0.5);
}

FVector FLane::At(double Distance, FVector* Direction) const
{
	for (int32 Index = 1; Index < Points.Num(); ++Index)
	{
		const double Piece = FVector::Dist(Points[Index - 1], Points[Index]);
		if (Distance <= Piece || Index == Points.Num() - 1)
		{
			if (Direction)
			{
				*Direction = (Points[Index] - Points[Index - 1]).GetSafeNormal();
			}
			return Points[Index - 1] + (Points[Index] - Points[Index - 1]) * (Piece > 0.0 ? FMath::Clamp(Distance / Piece, 0.0, 1.0) : 0.0);
		}
		Distance -= Piece;
	}
	return Points.IsEmpty() ? FVector::ZeroVector : Points[0];
}

void FGraph::Finish()
{
	for (FLane& Lane : Lanes)
	{
		Lane.Prev.Reset();
		Lane.Length = 0.0;
		for (int32 Index = 1; Index < Lane.Points.Num(); ++Index)
		{
			Lane.Length += FVector::Dist(Lane.Points[Index - 1], Lane.Points[Index]);
		}
	}
	for (int32 Index = 0; Index < Lanes.Num(); ++Index)
	{
		for (const int32 To : Lanes[Index].Next)
		{
			Lanes[To].Prev.AddUnique(Index);
		}
	}
}

TArray<int32> Components(const FGraph& Graph, int32& Largest, int32& Count)
{
	const int32 Num = Graph.Lanes.Num();
	TArray<int32> Order, Low, Component, Stack;
	Order.Init(INDEX_NONE, Num);
	Low.Init(0, Num);
	Component.Init(INDEX_NONE, Num);
	TArray<bool> OnStack;
	OnStack.Init(false, Num);
	TArray<TPair<int32, int32>> Calls;  // lane, next edge to try
	int32 Counter = 0;
	Count = 0;
	for (int32 Root = 0; Root < Num; ++Root)
	{
		if (Order[Root] != INDEX_NONE)
		{
			continue;
		}
		Calls.Add({Root, 0});
		Order[Root] = Low[Root] = Counter++;
		Stack.Add(Root);
		OnStack[Root] = true;
		while (!Calls.IsEmpty())
		{
			TPair<int32, int32>& Call = Calls.Last();
			const int32 Lane = Call.Key;
			if (Call.Value < Graph.Lanes[Lane].Next.Num())
			{
				const int32 To = Graph.Lanes[Lane].Next[Call.Value++];
				if (Order[To] == INDEX_NONE)
				{
					Order[To] = Low[To] = Counter++;
					Stack.Add(To);
					OnStack[To] = true;
					Calls.Add({To, 0});
				}
				else if (OnStack[To])
				{
					Low[Lane] = FMath::Min(Low[Lane], Order[To]);
				}
				continue;
			}
			if (Low[Lane] == Order[Lane])
			{
				int32 Member;
				do
				{
					Member = Stack.Pop();
					OnStack[Member] = false;
					Component[Member] = Count;
				} while (Member != Lane);
				++Count;
			}
			Calls.Pop();
			if (!Calls.IsEmpty())
			{
				Low[Calls.Last().Key] = FMath::Min(Low[Calls.Last().Key], Low[Lane]);
			}
		}
	}
	TArray<double> Size;
	Size.Init(0.0, Count);
	for (int32 Lane = 0; Lane < Num; ++Lane)
	{
		Size[Component[Lane]] += Graph.Lanes[Lane].Length;
	}
	Largest = INDEX_NONE;
	for (int32 Each = 0; Each < Count; ++Each)
	{
		Largest = Largest == INDEX_NONE || Size[Each] > Size[Largest] ? Each : Largest;
	}
	return Component;
}

double TightestRadius(const TArray<FVector>& Points, double MinStep, FVector& At)
{
	// Resample about MinStep apart, so the bend of a tessellated curve is measured over a span, not a sliver.
	TArray<FVector> Even;
	for (const FVector& Each : Points)
	{
		if (Even.IsEmpty() || FVector::Dist2D(Even.Last(), Each) >= MinStep)
		{
			Even.Add(Each);
		}
	}
	if (Points.Num() > 1 && Even.Num() > 1 && Even.Last() != Points.Last())
	{
		Even.Last() = Points.Last();
	}
	double Tightest = TNumericLimits<double>::Max();
	for (int32 Index = 1; Index + 1 < Even.Num(); ++Index)
	{
		const FVector2D A(Even[Index - 1]), B(Even[Index]), C(Even[Index + 1]);
		const double Twice = FMath::Abs((B - A) ^ (C - A));
		const double Radius = Twice > KINDA_SMALL_NUMBER ? (B - A).Size() * (C - B).Size() * (C - A).Size() / (2.0 * Twice) : TNumericLimits<double>::Max();
		if (Radius < Tightest)
		{
			Tightest = Radius;
			At = Even[Index];
		}
	}
	return Tightest;
}

bool Cross(const FLane& A, const FLane& B, FVector& At)
{
	for (int32 I = 1; I < A.Points.Num(); ++I)
	{
		for (int32 J = 1; J < B.Points.Num(); ++J)
		{
			const FVector2D P(A.Points[I - 1]), R = FVector2D(A.Points[I]) - P, Q(B.Points[J - 1]), S = FVector2D(B.Points[J]) - Q;
			const double Denominator = R ^ S;
			if (FMath::Abs(Denominator) < KINDA_SMALL_NUMBER)
			{
				continue;
			}
			const double T = ((Q - P) ^ S) / Denominator, U = ((Q - P) ^ R) / Denominator;
			// Each segment half open, so a crossing at a shared vertex counts once; not at either lane's very ends: lanes
			// that only share a start or an end do not cross.
			const bool bInside = T >= 0.0 && T < 1.0 && U >= 0.0 && U < 1.0;
			const FVector Hit = A.Points[I - 1] + (A.Points[I] - A.Points[I - 1]) * T;
			if (bInside && FVector::Dist2D(Hit, A.Points[0]) > 10.0 && FVector::Dist2D(Hit, A.Points.Last()) > 10.0
				&& FVector::Dist2D(Hit, B.Points[0]) > 10.0 && FVector::Dist2D(Hit, B.Points.Last()) > 10.0)
			{
				At = Hit;
				return true;
			}
		}
	}
	return false;
}

TArray<TArray<int32>> Conflicts(const FGraph& Graph)
{
	TArray<TArray<int32>> Out;
	Out.SetNum(Graph.Lanes.Num());
	for (const TArray<int32>& Zone : Graph.Zones)
	{
		for (int32 I = 0; I < Zone.Num(); ++I)
		{
			for (int32 J = I + 1; J < Zone.Num(); ++J)
			{
				const FLane& A = Graph.Lanes[Zone[I]];
				const FLane& B = Graph.Lanes[Zone[J]];
				if (A.Points.Num() < 2 || B.Points.Num() < 2)
				{
					continue;
				}
				FVector At;
				const bool bMerge = FVector::Dist(A.Points.Last(), B.Points.Last()) < 10.0 && FVector::Dist(A.Points[0], B.Points[0]) >= 10.0;
				if (bMerge || Cross(A, B, At))
				{
					Out[Zone[I]].Add(Zone[J]);
					Out[Zone[J]].Add(Zone[I]);
				}
			}
		}
	}
	return Out;
}

void AddProblem(TArray<TSharedPtr<FJsonValue>>& Problems, const TCHAR* Check, const FString& Text, const TArray<TSharedPtr<FJsonValue>>& At, int32 Count)
{
	if (At.IsEmpty() && Count <= 0)
	{
		return;
	}
	const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
	Row->SetStringField(TEXT("check"), Check);
	Row->SetNumberField(TEXT("count"), Count >= 0 ? Count : At.Num());
	Row->SetStringField(TEXT("text"), Text);
	Row->SetArrayField(TEXT("at"), At);
	Problems.Add(MakeShared<FJsonValueObject>(Row));
}

TSharedPtr<FJsonValue> Point(const FVector& At)
{
	return MakeShared<FJsonValueArray>(TArray<TSharedPtr<FJsonValue>>{
		MakeShared<FJsonValueNumber>(FMath::RoundToDouble(At.X)), MakeShared<FJsonValueNumber>(FMath::RoundToDouble(At.Y)), MakeShared<FJsonValueNumber>(FMath::RoundToDouble(At.Z))});
}
} // namespace McpLanes
