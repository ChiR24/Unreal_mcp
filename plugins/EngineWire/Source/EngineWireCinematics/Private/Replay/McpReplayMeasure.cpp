// Copyright (c) 2025 EngineWire Contributors
//
// manage_sequence verify_replay: the verdict on the live and replayed samples. An actor is missing when the replay
// has no counterpart for it, frozen when it moved live but (almost) not in the replay, and diverged when it moved in
// both but somewhere else: off the path it took live within its slack (a replay shows each position up to a recorded
// frame and a net update late, which is lag, not a wrong place). A killcam is the killer's view over the replay's last seconds.

#include "Replay/McpReplay.h"

#include "McpCinematicsFindings.h"

namespace McpReplay
{
namespace
{
double Travel(const TArray<FVector>& Path)
{
	double Sum = 0.0;
	for (int32 Index = 1; Index < Path.Num(); ++Index)
	{
		Sum += FVector::Dist(Path[Index - 1], Path[Index]);
	}
	return Sum;
}

// The distance from Point to the live path between samples From and To.
double OffPath(const TArray<FVector>& Path, const FVector& Point, int32 From, int32 To)
{
	From = FMath::Max(From, 0);
	To = FMath::Min(To, Path.Num() - 1);
	double Best = FVector::Dist(Point, Path[To]);
	for (int32 Index = From; Index < To; ++Index)
	{
		Best = FMath::Min(Best, FMath::PointDistToSegment(Point, Path[Index], Path[Index + 1]));
	}
	return Best;
}

double Round(double Value) { return FMath::RoundToDouble(Value * 10.0) / 10.0; }

FString Why(const FTrack& Track)
{
	return !Track.bReplicates ? TEXT("it does not replicate") : !Track.bReplicatesMovement ? TEXT("it does not replicate its movement") : TEXT("it replicates");
}
} // namespace

TSharedPtr<FJsonObject> Measure(const TArray<FTrack>& Tracks, const FKillcam* Killcam, double Interval, const FLimits& Limits)
{
	using McpCinematicsFindings::Finding;
	TMap<FString, TArray<FString>> At;
	const auto Add = [&At](const TCHAR* Check, const FString& Place) { At.FindOrAdd(Check).Add(Place); };
	TArray<TSharedPtr<FJsonValue>> Rows;
	bool bAnyMoved = false;
	for (const FTrack& Track : Tracks)
	{
		const double Live = Travel(Track.Live);
		const double Replayed = Travel(Track.Replay);
		bAnyMoved |= Live >= Limits.MovedCm;
		double MaxError = 0.0;
		int32 Moving = 0, Stuck = 0;
		const int32 Slack = FMath::CeilToInt(Track.SlackSeconds / Interval);
		for (int32 Index = 0; Index < Track.Replay.Num() && Index < Track.Live.Num(); ++Index)
		{
			MaxError = FMath::Max(MaxError, OffPath(Track.Live, Track.Replay[Index], Index - Slack, Index + Slack));
			if (Index > 0 && FVector::Dist(Track.Live[Index - 1], Track.Live[Index]) > 1.0)
			{
				++Moving;
				Stuck += FVector::Dist(Track.Replay[Index - 1], Track.Replay[Index]) < 0.01 ? 1 : 0;
			}
		}
		const FString Name = FString::Printf(TEXT("%s (%s)"), *Track.Label, *Track.Class);
		const bool bFrozen = !Track.Replay.IsEmpty() && Live >= Limits.MovedCm * 5.0 && Replayed < Live * Limits.FrozenShare;
		if (Track.Replay.IsEmpty())
		{
			Add(TEXT("missing_in_replay"), FString::Printf(TEXT("%s: %s%s"), *Name, *Why(Track), Track.bSpawned ? TEXT(" and was spawned in Play") : TEXT("")));
		}
		else if (bFrozen)
		{
			Add(TEXT("frozen_in_replay"), FString::Printf(TEXT("%s: moved %.0f cm, %.0f cm in the replay; %s"), *Name, Live, Replayed, *Why(Track)));
		}
		else if (MaxError > Limits.DivergeCm)
		{
			Add(TEXT("diverged"), FString::Printf(TEXT("%s: up to %.0f cm from where it was"), *Name, MaxError));
		}
		else if (!Track.bReplicatesMovement && Live >= Limits.MovedCm)
		{
			Add(TEXT("resimulated"), FString::Printf(TEXT("%s: %s"), *Name, *Why(Track)));
		}
		if (!bFrozen && Moving >= 4 && Stuck * 10 >= Moving * 3)
		{
			Add(TEXT("choppy"), FString::Printf(TEXT("%s: still in %d of %d replayed steps where it moved (net update rate %.0f Hz)"), *Name, Stuck, Moving, Track.NetUpdateHz));
		}
		const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("actor"), Track.Label);
		Row->SetStringField(TEXT("class"), Track.Class);
		Row->SetBoolField(TEXT("replicates"), Track.bReplicates);
		Row->SetBoolField(TEXT("replicatesMovement"), Track.bReplicatesMovement);
		Row->SetBoolField(TEXT("inReplay"), !Track.Replay.IsEmpty());
		Row->SetNumberField(TEXT("liveTravelCm"), Round(Live));
		Row->SetNumberField(TEXT("replayTravelCm"), Round(Replayed));
		Row->SetNumberField(TEXT("maxErrorCm"), Round(MaxError));
		Rows.Add(MakeShared<FJsonValueObject>(Row));
	}

	TSharedPtr<FJsonObject> KillcamRow;
	if (Killcam)
	{
		int32 Seen = 0;
		for (const bool bSeen : Killcam->VictimSeen)
		{
			Seen += bSeen ? 1 : 0;
		}
		const double Share = Killcam->VictimSeen.IsEmpty() ? 0.0 : static_cast<double>(Seen) / Killcam->VictimSeen.Num();
		if (!Killcam->bKillerFound || !Killcam->bVictimFound)
		{
			Add(TEXT("killcam_actor_missing"), !Killcam->bKillerFound ? Killcam->Killer : Killcam->Victim);
		}
		else if (Share < Limits.SeenShare)
		{
			Add(TEXT("killcam_victim_unseen"), FString::Printf(TEXT("%s from %s: in view %.0f%% of the last %.1f s"), *Killcam->Victim, *Killcam->Killer, Share * 100.0, Killcam->Seconds));
		}
		if (Killcam->Recorded + Interval < Killcam->Seconds)
		{
			Add(TEXT("killcam_window_short"), FString::Printf(TEXT("%.1f s asked, %.1f s recorded"), Killcam->Seconds, Killcam->Recorded));
		}
		KillcamRow = MakeShared<FJsonObject>();
		KillcamRow->SetStringField(TEXT("killer"), Killcam->Killer);
		KillcamRow->SetStringField(TEXT("victim"), Killcam->Victim);
		KillcamRow->SetNumberField(TEXT("seconds"), Killcam->Seconds);
		KillcamRow->SetNumberField(TEXT("victimSeenShare"), FMath::RoundToDouble(Share * 100.0) / 100.0);
	}

	TArray<TSharedPtr<FJsonValue>> Problems, Notes;
	const auto Report = [&At](TArray<TSharedPtr<FJsonValue>>& Into, const TCHAR* Check, const FString& Text)
	{
		const TArray<FString>* Places = At.Find(Check);
		Finding(Into, Check, Places ? Places->Num() : 0, Text, Places ? *Places : TArray<FString>());
	};
	Report(Problems, TEXT("missing_in_replay"), TEXT("Actors that moved in Play but are not in the replay: the replay only holds what replicates."));
	Report(Problems, TEXT("frozen_in_replay"), TEXT("Actors that moved in Play but stand still in the replay: their movement is not recorded."));
	Report(Problems, TEXT("diverged"), TEXT("Actors the replay shows somewhere else than they were."));
	Report(Problems, TEXT("killcam_actor_missing"), TEXT("The killcam's killer or victim is not in the replay."));
	Report(Problems, TEXT("killcam_victim_unseen"), TEXT("The killcam, from the killer's eyes, does not show the victim for most of its window."));
	Report(Problems, TEXT("killcam_window_short"), TEXT("The replay is shorter than the killcam window."));
	Report(Notes, TEXT("resimulated"), TEXT("Actors the replay shows right although their movement is not recorded: the replay runs their own movement again, so a push from play (a hit, a player) will be missing."));
	Report(Notes, TEXT("choppy"), TEXT("Actors whose replay stands still between net updates while they moved: raise their net update rate for smooth replays."));
	Finding(Notes, TEXT("nothing_moved"), bAnyMoved ? 0 : 1, TEXT("Nothing moved while recording: the replay was not put to the test."));

	const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetStringField(TEXT("verdict"), Problems.IsEmpty() ? TEXT("ok") : TEXT("problems"));
	Out->SetArrayField(TEXT("problems"), Problems);
	Out->SetArrayField(TEXT("notes"), Notes);
	Out->SetNumberField(TEXT("tracked"), Tracks.Num());
	Out->SetNumberField(TEXT("intervalSeconds"), Interval);
	Out->SetArrayField(TEXT("rows"), Rows);
	if (KillcamRow)
	{
		Out->SetObjectField(TEXT("killcam"), KillcamRow);
	}
	return Out;
}
} // namespace McpReplay
