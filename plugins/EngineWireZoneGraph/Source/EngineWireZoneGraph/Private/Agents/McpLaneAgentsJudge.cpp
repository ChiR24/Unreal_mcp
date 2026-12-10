// Copyright (c) 2025 EngineWire Contributors
//
// The verdict on watched lane agents (Judge in McpLaneAgents.h): pure, from snapshots of where each agent was.

#include "Agents/McpLaneAgents.h"

#include "Lanes/McpLanes.h"

namespace McpLaneAgents
{
namespace
{
struct FTrack
{
	FVector First = FVector::ZeroVector;
	FVector Last = FVector::ZeroVector;
	double FirstSeconds = 0.0;
	double LastSeconds = 0.0;
	double PathCm = 0.0;
	double RadiusCm = 0.0;
	bool bOff = false;
	TSet<int64> Lanes;
	TArray<TPair<double, FVector>> Seen;  // when, where
};

// Stuck: through the second half of the watch it stayed within a disc of StuckCm (or two agent widths) about where it
// was on average then, and ended that half no farther than the disc's radius from where it began it: standing, or pushed
// to and fro in a pile-up, which a path length would count as moving. A walker that kept going one way is not stuck
// however short the half: its way from first to last sample is most of the path it walked, at a walking pace. A watch
// cut to 1.1 s on a slow renderer (0.55 s a half, 80 cm at 150 cm/s) called all thirty walkers of a promenade stuck.
bool Stuck(const FTrack& Track, double From, double StuckCm)
{
	FVector Mean = FVector::ZeroVector;
	const TPair<double, FVector>* First = nullptr;
	const TPair<double, FVector>* Last = nullptr;
	double PathCm = 0.0;
	int32 Count = 0;
	for (const TPair<double, FVector>& Each : Track.Seen)
	{
		if (Each.Key >= From)
		{
			Mean += Each.Value;
			PathCm += Last ? FVector::Dist2D(Last->Value, Each.Value) : 0.0;
			First = First ? First : &Each;
			Last = &Each;
			++Count;
		}
	}
	if (Count < 2)
	{
		return false;
	}
	Mean /= Count;
	const double NetCm = FVector::Dist2D(First->Value, Last->Value);
	const double Seconds = FMath::Max(Last->Key - First->Key, KINDA_SMALL_NUMBER);
	if (NetCm >= 0.7 * PathCm && NetCm / Seconds >= 20.0)
	{
		return false;  // kept going one way
	}
	const double Reach = FMath::Max(StuckCm, 4.0 * Track.RadiusCm);
	return NetCm <= Reach &&
		!Track.Seen.ContainsByPredicate([&](const TPair<double, FVector>& Each) { return Each.Key >= From && FVector::Dist2D(Each.Value, Mean) > Reach; });
}

// Pairs of agents closer than Share of their radii summed, found through a grid of cells as wide as the largest pair.
void Overlaps(const FSnapshot& Snapshot, double Share, TSet<TPair<uint64, uint64>>& Pairs, TArray<FVector>& Where)
{
	double Cell = 1.0;
	for (const FSample& Each : Snapshot.Agents)
	{
		Cell = FMath::Max(Cell, 2.0 * Each.RadiusCm * Share);
	}
	TMultiMap<FIntPoint, int32> Grid;
	const auto Key = [Cell](const FVector& At) { return FIntPoint(FMath::FloorToInt32(At.X / Cell), FMath::FloorToInt32(At.Y / Cell)); };
	for (int32 Index = 0; Index < Snapshot.Agents.Num(); ++Index)
	{
		Grid.Add(Key(Snapshot.Agents[Index].At), Index);
	}
	TArray<int32> Near;
	for (int32 Index = 0; Index < Snapshot.Agents.Num(); ++Index)
	{
		const FSample& A = Snapshot.Agents[Index];
		const FIntPoint Home = Key(A.At);
		for (int32 DX = -1; DX <= 1; ++DX)
		{
			for (int32 DY = -1; DY <= 1; ++DY)
			{
				Near.Reset();
				Grid.MultiFind(Home + FIntPoint(DX, DY), Near);
				for (const int32 Other : Near)
				{
					const FSample& B = Snapshot.Agents[Other];
					if (Other <= Index || FVector::Dist2D(A.At, B.At) >= Share * (A.RadiusCm + B.RadiusCm))
					{
						continue;
					}
					const TPair<uint64, uint64> Pair(FMath::Min(A.Id, B.Id), FMath::Max(A.Id, B.Id));
					if (!Pairs.Contains(Pair))
					{
						Pairs.Add(Pair);
						Where.Add((A.At + B.At) * 0.5);
					}
				}
			}
		}
	}
}

TArray<TSharedPtr<FJsonValue>> Points(const TArray<FVector>& Where, int32 Max = 20)
{
	TArray<TSharedPtr<FJsonValue>> Out;
	for (int32 Index = 0; Index < Where.Num() && Index < Max; ++Index)
	{
		Out.Add(McpLanes::Point(Where[Index]));
	}
	return Out;
}
} // namespace

TSharedPtr<FJsonObject> Judge(const TArray<FSnapshot>& Snapshots, int32 LanesTotal, const FJudgeOptions& Options)
{
	TMap<uint64, FTrack> Tracks;
	TSet<TPair<uint64, uint64>> Pairs;
	TArray<FVector> OverlapAt, NoLaneAt, StuckAt;
	TArray<TSharedPtr<FJsonValue>> OffRows;
	TSet<int64> Lanes;
	int32 Off = 0;
	for (const FSnapshot& Snapshot : Snapshots)
	{
		for (const FSample& Each : Snapshot.Agents)
		{
			FTrack* Track = Tracks.Find(Each.Id);
			if (!Track)
			{
				Track = &Tracks.Add(Each.Id);
				Track->First = Track->Last = Each.At;
				Track->FirstSeconds = Snapshot.Seconds;
			}
			Track->PathCm += FVector::Dist2D(Track->Last, Each.At);
			Track->Last = Each.At;
			Track->LastSeconds = Snapshot.Seconds;
			Track->RadiusCm = Each.RadiusCm;
			Track->Seen.Emplace(Snapshot.Seconds, Each.At);
			if (Each.bOnLane)
			{
				Track->Lanes.Add(Each.Lane);
				Lanes.Add(Each.Lane);
			}
			if (Each.bOnLane && !Track->bOff && FVector::Dist2D(Each.At, Each.LaneAt) > Each.HalfWidthCm + Each.RadiusCm + Options.OffLaneSlackCm)
			{
				Track->bOff = true;
				if (OffRows.Num() < 20)
				{
					const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
					Row->SetField(TEXT("at"), McpLanes::Point(Each.At));
					Row->SetField(TEXT("laneAt"), McpLanes::Point(Each.LaneAt));
					Row->SetNumberField(TEXT("offCm"), FMath::RoundToDouble(FVector::Dist2D(Each.At, Each.LaneAt)));
					Row->SetNumberField(TEXT("halfWidthCm"), Each.HalfWidthCm);
					Row->SetNumberField(TEXT("seconds"), FMath::RoundToDouble((Snapshot.Seconds - Snapshots[0].Seconds) * 10.0) / 10.0);
					OffRows.Add(MakeShared<FJsonValueObject>(Row));
				}
				++Off;
			}
		}
		Overlaps(Snapshot, Options.OverlapShare, Pairs, OverlapAt);
	}
	const double Watched = Snapshots.Num() > 1 ? Snapshots.Last().Seconds - Snapshots[0].Seconds : 0.0;
	int32 Moving = 0;
	double PathCm = 0.0, TrackSeconds = 0.0;
	for (const TPair<uint64, FTrack>& Each : Tracks)
	{
		const FTrack& Track = Each.Value;
		PathCm += Track.PathCm;
		TrackSeconds += Track.LastSeconds - Track.FirstSeconds;
		if (Track.LastSeconds - Track.FirstSeconds >= Watched * 0.5 && Stuck(Track, Snapshots.Last().Seconds - Watched * 0.5, Options.StuckCm))
		{
			StuckAt.Add(Track.Last);
		}
		else
		{
			++Moving;
		}
	}
	if (!Snapshots.IsEmpty())
	{
		for (const FSample& Each : Snapshots.Last().Agents)
		{
			if (!Each.bOnLane)
			{
				NoLaneAt.Add(Each.At);
			}
		}
	}
	TArray<TSharedPtr<FJsonValue>> Problems;
	McpLanes::AddProblem(Problems, TEXT("no_agents"), TEXT("No Mass agent on a lane was found while watching: no Mass Spawner spawned any (is one in the level, set to spawn on Begin Play, with a ZoneGraph generator?), or the lanes were never built."), {}, Tracks.IsEmpty() ? 1 : 0);
	McpLanes::AddProblem(Problems, TEXT("no_lane"), TEXT("Agents with no lane: spawned off the lanes, or their lane went away."), Points(NoLaneAt), NoLaneAt.Num());
	McpLanes::AddProblem(Problems, TEXT("off_lane"), TEXT("Agents farther from their lane than half its width, their radius and the slack (at, the lane point laneAt, offCm, halfWidthCm, seconds into the watch)."), OffRows, Off);
	McpLanes::AddProblem(Problems, TEXT("stuck"), FString::Printf(TEXT("Agents that stayed within %.0f cm (or two of their widths) of one place through the second half of the watch, getting nowhere: at a lane end leading nowhere, or in a pile-up."), Options.StuckCm), Points(StuckAt), StuckAt.Num());
	McpLanes::AddProblem(Problems, TEXT("overlap"), TEXT("Agents driving through each other (closer than half their radii summed): a faster one catching a slower one on its lane, or where lanes cross or merge with nothing making one wait."), Points(OverlapAt), OverlapAt.Num());
	const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetStringField(TEXT("verdict"), Problems.IsEmpty() ? TEXT("ok") : TEXT("problems"));
	Out->SetNumberField(TEXT("agents"), Tracks.Num());
	Out->SetNumberField(TEXT("moving"), Moving);
	Out->SetNumberField(TEXT("watchedSeconds"), FMath::RoundToDouble(Watched * 10.0) / 10.0);
	Out->SetNumberField(TEXT("snapshots"), Snapshots.Num());
	Out->SetNumberField(TEXT("meanSpeedCmS"), FMath::RoundToDouble(TrackSeconds > 0.0 ? PathCm / TrackSeconds : 0.0));
	Out->SetNumberField(TEXT("distanceM"), FMath::RoundToDouble(PathCm / 100.0));
	Out->SetNumberField(TEXT("lanesDriven"), Lanes.Num());
	Out->SetNumberField(TEXT("lanesTotal"), LanesTotal);
	Out->SetArrayField(TEXT("problems"), Problems);
	return Out;
}
} // namespace McpLaneAgents
