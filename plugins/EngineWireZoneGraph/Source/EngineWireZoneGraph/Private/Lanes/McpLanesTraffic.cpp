// Copyright (c) 2025 EngineWire Contributors
//
// The traffic simulation (FTraffic in McpLanes.h): Intelligent Driver Model cars on the lane graph, with claims on
// intersection lanes so conflicting lanes are never driven at once.

#include "Lanes/McpLanes.h"

namespace McpLanes
{
namespace
{
struct FCar
{
	int32 Lane = INDEX_NONE;
	int32 Next = INDEX_NONE;
	double S = 0.0;
	double V = 0.0;
	double Stood = 0.0;  // seconds standing still
	bool bClaimed = false;
	bool bGone = false;
};
} // namespace

FTraffic Simulate(const FGraph& Graph, const TArray<TArray<int32>>& Conflict, const FTrafficOptions& O)
{
	FTraffic Out;
	const int32 NumLanes = Graph.Lanes.Num();
	Out.LaneTrips.Init(0, NumLanes);
	FRandomStream Random(O.Seed);
	double Total = 0.0;
	for (int32 L = 0; L < NumLanes; ++L)
	{
		FVector At;
		const double Radius = TightestRadius(Graph.Lanes[L].Points, 100.0, At);
		Out.LaneLimit.Add(FMath::Min(O.SpeedCmS, FMath::Sqrt(O.LateralCmS2 * Radius)));
		Total += Conflict[L].IsEmpty() ? Graph.Lanes[L].Length : 0.0;
	}
	const auto PickNext = [&](int32 Lane) { const TArray<int32>& Next = Graph.Lanes[Lane].Next; return Next.IsEmpty() ? INDEX_NONE : Next[Random.RandRange(0, Next.Num() - 1)]; };
	// Cars on lanes outside intersections, spread by length, never closer than a car and a gap.
	TArray<FCar> Cars;
	for (int32 Try = 0; Try < O.Vehicles * 50 && Cars.Num() < O.Vehicles && Total > 0.0; ++Try)
	{
		double Draw = Random.FRand() * Total;
		int32 Lane = 0;
		for (; Lane < NumLanes; ++Lane)
		{
			Draw -= Conflict[Lane].IsEmpty() ? Graph.Lanes[Lane].Length : 0.0;
			if (Draw <= 0.0 && Conflict[Lane].IsEmpty())
			{
				break;
			}
		}
		const double S = Random.FRand() * Graph.Lanes[FMath::Min(Lane, NumLanes - 1)].Length;
		if (Lane >= NumLanes || Cars.ContainsByPredicate([&](const FCar& C) { return C.Lane == Lane && FMath::Abs(C.S - S) < O.LengthCm + O.GapCm; }))
		{
			continue;
		}
		FCar& Car = Cars.AddDefaulted_GetRef();
		Car.Lane = Lane;
		Car.S = S;
		Car.Next = PickNext(Lane);
	}
	Out.Placed = Cars.Num();
	TArray<int32> Holding;  // cars on or claiming each lane
	double SpeedSum = 0.0, Samples = 0.0, AllStill = 0.0;
	for (double T = 0.0; T < O.Seconds && Cars.ContainsByPredicate([](const FCar& C) { return !C.bGone; }); T += O.StepSeconds)
	{
		Holding.Init(0, NumLanes);
		TArray<TArray<int32>> OnLane;
		OnLane.SetNum(NumLanes);
		for (int32 C = 0; C < Cars.Num(); ++C)
		{
			if (!Cars[C].bGone)
			{
				OnLane[Cars[C].Lane].Add(C);
				++Holding[Cars[C].Lane];
				Holding[Cars[C].Next == INDEX_NONE ? Cars[C].Lane : Cars[C].Next] += Cars[C].bClaimed;
			}
		}
		for (TArray<int32>& Lane : OnLane)
		{
			Lane.Sort([&](int32 A, int32 B) { return Cars[A].S < Cars[B].S; });
		}
		// An intersection lane is free when no lane conflicting with it holds or has claimed a car, and the lanes it leads
		// to have room for one more (a car does not enter an intersection it cannot leave).
		const auto Free = [&](int32 Lane)
		{
			return !Conflict[Lane].ContainsByPredicate([&](int32 Other) { return Holding[Other] > 0; })
				&& !Graph.Lanes[Lane].Next.ContainsByPredicate([&](int32 Exit)
				{
					// Room for every car already on or bound for the intersection lane, and this one.
					return !OnLane[Exit].IsEmpty() && Cars[OnLane[Exit][0]].S < (Holding[Lane] + 1) * (O.LengthCm + O.GapCm);
				});
		};
		bool bAnyMoving = false;
		for (int32 L = 0; L < NumLanes; ++L)
		{
			for (int32 K = 0; K < OnLane[L].Num(); ++K)
			{
				FCar& Car = Cars[OnLane[L][K]];
				const FLane& Lane = Graph.Lanes[L];
				const double Limit = Out.LaneLimit[L];
				double Gap = TNumericLimits<double>::Max(), LeaderV = 0.0;
				if (K + 1 < OnLane[L].Num())
				{
					Gap = Cars[OnLane[L][K + 1]].S - Car.S - O.LengthCm;
					LeaderV = Cars[OnLane[L][K + 1]].V;
				}
				else if (Car.Next != INDEX_NONE)
				{
					const double Left = Lane.Length - Car.S;
					// An intersection lane is claimed when the car could stop no sooner, and only while nothing conflicts.
					if (!Car.bClaimed && !Conflict[Car.Next].IsEmpty() && Left < Car.V * Car.V / (2.0 * O.BrakeCmS2) + O.GapCm + 300.0 && Free(Car.Next))
					{
						Car.bClaimed = true;
						++Holding[Car.Next];
					}
					if (!Conflict[Car.Next].IsEmpty() && !Car.bClaimed)
					{
						Gap = Left;  // the stop line
					}
					else if (!OnLane[Car.Next].IsEmpty())
					{
						Gap = Left + Cars[OnLane[Car.Next][0]].S - O.LengthCm;
						LeaderV = Cars[OnLane[Car.Next][0]].V;
					}
				}
				// The Intelligent Driver Model, toward the lane's limit, or the next lane's when it is lower and near.
				const double V0 = Car.Next != INDEX_NONE && Lane.Length - Car.S < 2000.0 ? FMath::Min(Limit, Out.LaneLimit[Car.Next]) : Limit;
				const double Wanted = O.GapCm + Car.V * O.HeadwaySeconds + Car.V * (Car.V - LeaderV) / (2.0 * FMath::Sqrt(O.AccelCmS2 * O.BrakeCmS2));
				const double Accel = O.AccelCmS2 * (1.0 - FMath::Pow(Car.V / FMath::Max(V0, 1.0), 4.0) - (Gap < TNumericLimits<double>::Max() ? FMath::Square(FMath::Max(Wanted, O.GapCm) / FMath::Max(Gap, 1.0)) : 0.0));
				Car.V = FMath::Max(0.0, Car.V + Accel * O.StepSeconds);
				Car.S += FMath::Min(Car.V * O.StepSeconds, FMath::Max(0.0, Gap - 1.0));
				Car.Stood = Car.V < 20.0 ? Car.Stood + O.StepSeconds : 0.0;
				bAnyMoving |= Car.V >= 20.0;
				SpeedSum += Car.V;
				Samples += 1.0;
				if (Car.Stood >= 60.0)
				{
					Out.JamLanes.AddUnique(L);
				}
				if (Car.S < Lane.Length)
				{
					continue;
				}
				++Out.LaneTrips[L];
				++Out.Trips;
				if (Car.Next == INDEX_NONE)
				{
					Car.bGone = true;
					Out.Stranded.Add(Lane.Points.Last());
					continue;
				}
				Car.S -= Lane.Length;
				Car.Lane = Car.Next;
				Car.Next = PickNext(Car.Lane);
				Car.bClaimed = false;
			}
		}
		Out.SimSeconds = T + O.StepSeconds;
		AllStill = bAnyMoving ? 0.0 : AllStill + O.StepSeconds;
		if (AllStill >= 30.0)
		{
			Out.GridlockAt = Out.SimSeconds;
			for (const FCar& Car : Cars)
			{
				if (!Car.bGone)
				{
					Out.GridlockLanes.AddUnique(Car.Lane);
				}
			}
			break;
		}
	}
	Out.MeanSpeedCmS = Samples > 0.0 ? SpeedSum / Samples : 0.0;
	return Out;
}
} // namespace McpLanes
