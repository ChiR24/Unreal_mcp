// Copyright (c) 2025 EngineWire Contributors
//
// manage_sequence verify_photo_mode: the verdict on what the probe saw. A pause leaks when an actor moves or the world
// clock runs while the game is paused; the free camera's envelope is cramped when the radius most directions reach is
// too short to frame a shot, and the player is hidden when most of that envelope cannot see them.

#include "PhotoMode/McpPhotoMode.h"

#include "McpCinematicsFindings.h"

namespace McpPhotoMode
{
TArray<FVector> Directions(int32 Count)
{
	TArray<FVector> Out;
	const double Golden = PI * (3.0 - FMath::Sqrt(5.0));
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const double Z = 1.0 - 2.0 * (Index + 0.5) / Count;
		const double Ring = FMath::Sqrt(FMath::Max(0.0, 1.0 - Z * Z));
		Out.Add(FVector(Ring * FMath::Cos(Golden * Index), Ring * FMath::Sin(Golden * Index), Z));
	}
	return Out;
}

double SuggestedRadius(const FEnvelope& Envelope, const FLimits& Limits)
{
	TArray<double> Free;
	for (int32 Index = 0; Index < Envelope.Directions.Num() && Index < Envelope.FreeCm.Num(); ++Index)
	{
		if (Envelope.Directions[Index].Z >= -0.5)
		{
			Free.Add(FMath::Min(Envelope.FreeCm[Index], Envelope.MaxRadiusCm));
		}
	}
	if (Free.IsEmpty() || Envelope.bStartBlocked)
	{
		return 0.0;
	}
	Free.Sort();
	const int32 Keep = FMath::CeilToInt(Limits.Coverage * Free.Num());
	return Free[FMath::Clamp(Free.Num() - Keep, 0, Free.Num() - 1)];
}

namespace
{
double Round(double Value) { return FMath::RoundToDouble(Value * 10.0) / 10.0; }

// The actors that stop the most sweeps (not aimed at the floor) short of Radius, most first.
TArray<FString> Blockers(const FEnvelope& Envelope, double Radius)
{
	TMap<FString, int32> Count;
	for (int32 Index = 0; Index < Envelope.HitBy.Num() && Index < Envelope.FreeCm.Num(); ++Index)
	{
		if (!Envelope.HitBy[Index].IsEmpty() && Envelope.FreeCm[Index] < Radius && Envelope.Directions[Index].Z >= -0.5)
		{
			++Count.FindOrAdd(Envelope.HitBy[Index]);
		}
	}
	Count.ValueSort([](int32 A, int32 B) { return A > B; });
	TArray<FString> Out;
	for (const TPair<FString, int32>& Pair : Count)
	{
		Out.Add(FString::Printf(TEXT("%s stops %d of %d directions"), *Pair.Key, Pair.Value, Envelope.Directions.Num()));
	}
	return Out;
}
} // namespace

TSharedPtr<FJsonObject> Measure(const TArray<FMover>& Movers, int32 Watched, double WorldSeconds, double RealSeconds, const FEnvelope& Envelope,
	const TArray<FString>& Widgets, const FLimits& Limits)
{
	using McpCinematicsFindings::Finding;
	TArray<TSharedPtr<FJsonValue>> Problems, Notes, Rows;
	TArray<FString> Leaks;
	for (const FMover& Mover : Movers)
	{
		Leaks.Add(FString::Printf(TEXT("%s (%s): %.0f cm, %.0f deg; %s"), *Mover.Label, *Mover.Class, Mover.MovedCm, Mover.TurnedDeg, *Mover.Why));
		const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("actor"), Mover.Label);
		Row->SetStringField(TEXT("class"), Mover.Class);
		Row->SetNumberField(TEXT("movedCm"), Round(Mover.MovedCm));
		Row->SetNumberField(TEXT("turnedDeg"), Round(Mover.TurnedDeg));
		Row->SetStringField(TEXT("why"), Mover.Why);
		Rows.Add(MakeShared<FJsonValueObject>(Row));
	}
	Finding(Problems, TEXT("moves_while_paused"), Movers.Num(), TEXT("Actors that move while the game is paused: a photo shows them mid-motion and they drift between shots."), Leaks);
	Finding(Problems, TEXT("clock_runs_while_paused"), WorldSeconds > 1e-3 ? 1 : 0, TEXT("The world clock runs while the game is paused: timers and time-driven materials go on."),
		{FString::Printf(TEXT("%.2f s of game time in %.2f s paused"), WorldSeconds, RealSeconds)});
	Finding(Problems, TEXT("camera_starts_inside"), Envelope.bStartBlocked ? 1 : 0, TEXT("The player's view point is inside geometry: a free camera starting there is stuck."));

	const double Radius = SuggestedRadius(Envelope, Limits);
	Finding(Problems, TEXT("cramped_envelope"), !Envelope.bStartBlocked && Radius < Limits.MinRadiusCm ? 1 : 0,
		FString::Printf(TEXT("The free camera reaches %.0f cm in %.0f%% of directions, short of %.0f cm."), Radius, Limits.Coverage * 100.0, Limits.MinRadiusCm), Blockers(Envelope, Limits.MinRadiusCm));
	int32 Seen = 0;
	for (const bool bSeen : Envelope.PawnSeen)
	{
		Seen += bSeen ? 1 : 0;
	}
	// With no pawn, or no envelope to look from (the camera starts blocked), the player was not looked for: that is
	// said, not read as seen from everywhere.
	const bool bLooked = !Envelope.PawnSeen.IsEmpty();
	const double SeenShare = bLooked ? static_cast<double>(Seen) / Envelope.PawnSeen.Num() : 0.0;
	Finding(Problems, TEXT("player_hidden"), bLooked && SeenShare < Limits.SeenShare ? 1 : 0, TEXT("From most of the free camera's envelope the player is behind something."),
		{FString::Printf(TEXT("seen from %.0f%% of %d positions"), SeenShare * 100.0, Envelope.PawnSeen.Num())});
	Finding(Notes, TEXT("hud_visible"), Widgets.Num(), TEXT("Widgets on screen while paused: a photo mode hides them."), Widgets);
	Finding(Notes, TEXT("player_not_checked"), bLooked ? 0 : 1, TEXT("Whether the player stays in view was not checked: there is no player pawn, or the free camera has no room to move (it starts blocked)."));
	Finding(Notes, TEXT("nothing_to_watch"), Watched == 0 ? 1 : 0, TEXT("No movable actor in the level: the pause was not put to the test."));

	TArray<double> Free = Envelope.FreeCm;
	Free.Sort();
	const TSharedPtr<FJsonObject> Reach = MakeShared<FJsonObject>();
	Reach->SetNumberField(TEXT("directions"), Envelope.Directions.Num());
	Reach->SetNumberField(TEXT("maxRadiusCm"), Envelope.MaxRadiusCm);
	Reach->SetNumberField(TEXT("probeRadiusCm"), Envelope.ProbeCm);
	Reach->SetNumberField(TEXT("suggestedRadiusCm"), Round(Radius));
	Reach->SetNumberField(TEXT("freeMinCm"), Free.IsEmpty() ? 0.0 : Round(Free[0]));
	Reach->SetNumberField(TEXT("freeMedianCm"), Free.IsEmpty() ? 0.0 : Round(Free[Free.Num() / 2]));
	if (bLooked)
	{
		Reach->SetNumberField(TEXT("playerSeenShare"), FMath::RoundToDouble(SeenShare * 100.0) / 100.0);
	}

	const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetStringField(TEXT("verdict"), Problems.IsEmpty() ? TEXT("ok") : TEXT("problems"));
	Out->SetArrayField(TEXT("problems"), Problems);
	Out->SetArrayField(TEXT("notes"), Notes);
	Out->SetNumberField(TEXT("watched"), Watched);
	Out->SetNumberField(TEXT("pausedSeconds"), Round(RealSeconds));
	Out->SetNumberField(TEXT("worldSecondsWhilePaused"), FMath::RoundToDouble(WorldSeconds * 1000.0) / 1000.0);
	Out->SetArrayField(TEXT("movers"), Rows);
	Out->SetObjectField(TEXT("envelope"), Reach);
	return Out;
}
} // namespace McpPhotoMode
