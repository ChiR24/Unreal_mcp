// Copyright (c) 2025 EngineWire Contributors
//
// The numbers of a gameplay camera probe. Jitter is the zig-zag left after smooth motion: the third difference of
// four samples (p3 - 3 p2 + 3 p1 - p0) is eight times the amplitude of a step-to-step zig-zag, next to nothing for
// any smooth path, and one spike pair at a kink, so a zig-zag is three in a row turning against each other. A pop is a single step in which the camera moves farther than the pawn
// by more than PopCm: a spring arm snapping in and out of a wall. Hidden stretches are timed, so a pillar the camera
// passes for two frames is told from one it stays behind.

#include "Camera/McpGameCamera.h"

#include "Dom/JsonObject.h"
#include "McpCinematicsFindings.h"

namespace McpGameCamera
{
namespace
{
double Round(double Value, double Inverse) { return FMath::RoundToDouble(Value * Inverse) / Inverse; }

// The third difference at each sample, of the camera's place (cm) and of its turn (yaw, pitch in degrees); zero where
// four samples do not fit.
void ThirdDifferences(const TArray<FSample>& Samples, TArray<FVector>& OutCm, TArray<FVector>& OutDeg)
{
	OutCm.Init(FVector::ZeroVector, Samples.Num());
	OutDeg.Init(FVector::ZeroVector, Samples.Num());
	const auto Turn = [](const FSample& From, const FSample& To)
	{
		const FRotator Delta = (To.Rotation - From.Rotation).GetNormalized();
		return FVector(Delta.Yaw, Delta.Pitch, 0.0);
	};
	for (int32 Index = 1; Index + 2 < Samples.Num(); ++Index)
	{
		const FSample& P0 = Samples[Index - 1];
		const FSample& P1 = Samples[Index];
		const FSample& P2 = Samples[Index + 1];
		const FSample& P3 = Samples[Index + 2];
		OutCm[Index] = P3.Camera - 3.0 * P2.Camera + 3.0 * P1.Camera - P0.Camera;
		OutDeg[Index] = Turn(P2, P3) - 2.0 * Turn(P1, P2) + Turn(P0, P1);
	}
}

// The samples in a zig-zag: three third differences in a row over the limit, each pointing against the one before. A
// single kink (a start, a stop, an arm reaching its length) gives only two, so it is not jitter.
TArray<bool> ZigZag(const TArray<FVector>& Diffs, double Limit)
{
	const auto Over = [&](int32 Index) { return Diffs.IsValidIndex(Index) && Diffs[Index].Size() / 8.0 > Limit; };
	const auto Flips = [&](int32 Index) { return Over(Index) && Over(Index + 1) && FVector::DotProduct(Diffs[Index], Diffs[Index + 1]) < 0.0; };
	TArray<bool> Out;
	Out.Init(false, Diffs.Num());
	for (int32 Index = 0; Index + 2 < Diffs.Num(); ++Index)
	{
		if (Flips(Index) && Flips(Index + 1))
		{
			Out[Index] = Out[Index + 1] = Out[Index + 2] = true;
		}
	}
	return Out;
}

FString At(const FSample& Sample) { return FString::Printf(TEXT("%.2f s"), Sample.Time); }

double Median(TArray<double> Values)
{
	if (Values.IsEmpty())
	{
		return 0.0;
	}
	Values.Sort();
	return Values[Values.Num() / 2];
}
} // namespace

FVector2D Project(const FSample& View, const FVector& Point, bool& bInFront)
{
	const FVector Local = View.Rotation.UnrotateVector(Point - View.Camera);  // x forward, y right, z up
	bInFront = Local.X > 1.0;
	const double HalfWidth = FMath::Tan(FMath::DegreesToRadians(View.Fov * 0.5)) * FMath::Max(Local.X, 1.0);
	return FVector2D(Local.Y / HalfWidth, Local.Z / (HalfWidth / FMath::Max(View.Aspect, 0.1f)));
}

TSharedPtr<FJsonObject> Measure(const TArray<FSample>& Samples, const TArray<FString>& TargetNames, const FLimits& Limits)
{
	using McpCinematicsFindings::Finding;
	TArray<TSharedPtr<FJsonValue>> Problems, Notes, TargetRows;
	TArray<FString> LostAt, ClipAt, PopAt, JitterAt, WhipAt, FovAt, HiddenAt, BriefAt;
	int32 Lost = 0, Clipped = 0, Pops = 0, Jitter = 0, Whips = 0, FovJumps = 0, Rolled = 0, HiddenFrames = 0, Hidden = 0, Brief = 0;
	TArray<double> Heights, Distances;
	double MaxTurn = 0.0, MaxRoll = 0.0, HiddenSince = -1.0, Travel = 0.0;
	const double Step = Samples.Num() > 1 ? (Samples.Last().Time - Samples[0].Time) / (Samples.Num() - 1) : 1.0 / 60.0;
	for (int32 Index = 0; Index < Samples.Num(); ++Index)
	{
		const FSample& Now = Samples[Index];
		bool bInFront = false;
		const FVector2D Screen = Project(Now, Now.Pawn, bInFront);
		if (!bInFront || FMath::Abs(Screen.X) > Limits.SafeFrame || FMath::Abs(Screen.Y) > Limits.SafeFrame)
		{
			++Lost;
			LostAt.Add(FString::Printf(TEXT("%s (%.2f, %.2f)"), *At(Now), Screen.X, Screen.Y));
		}
		const double Distance = FVector::Dist(Now.Camera, Now.Pawn);
		Distances.Add(Distance);
		const double HalfHeight = FMath::Tan(FMath::DegreesToRadians(Now.Fov * 0.5)) * Distance / FMath::Max(Now.Aspect, 0.1f);
		Heights.Add(HalfHeight > 0.0 ? Now.PawnHeight / (2.0 * HalfHeight) : 0.0);
		if (Now.bClipped)
		{
			++Clipped;
			ClipAt.Add(At(Now));
		}
		MaxRoll = FMath::Max(MaxRoll, FMath::Abs(static_cast<double>(Now.Rotation.Roll)));
		Rolled += FMath::Abs(Now.Rotation.Roll) > 0.5f ? 1 : 0;
		// Hidden stretches, timed from the first hidden sample to the first seen one.
		HiddenFrames += Now.bPawnHidden ? 1 : 0;
		if (Now.bPawnHidden && HiddenSince < 0.0)
		{
			HiddenSince = Now.Time;
		}
		if (HiddenSince >= 0.0 && (!Now.bPawnHidden || Index == Samples.Num() - 1))
		{
			const double Length = Now.Time - HiddenSince + (Now.bPawnHidden ? Step : 0.0);
			const FString Stretch = FString::Printf(TEXT("%.2f s for %.2f s"), HiddenSince, Length);
			(Length >= Limits.HiddenSeconds ? HiddenAt : BriefAt).Add(Stretch);
			(Length >= Limits.HiddenSeconds ? Hidden : Brief) += 1;
			HiddenSince = -1.0;
		}
		if (Index == 0)
		{
			continue;
		}
		const FSample& Before = Samples[Index - 1];
		Travel += FVector::Dist(Now.Pawn, Before.Pawn);
		const double Beyond = ((Now.Camera - Before.Camera) - (Now.Pawn - Before.Pawn)).Size();
		if (Beyond > Limits.PopCm)
		{
			++Pops;
			PopAt.Add(FString::Printf(TEXT("%s (%.0f cm)"), *At(Now), Beyond));
		}
		const double Turn = FMath::RadiansToDegrees(Now.Rotation.Quaternion().AngularDistance(Before.Rotation.Quaternion())) / Step;
		MaxTurn = FMath::Max(MaxTurn, Turn);
		if (Turn > Limits.MaxTurnDegS)
		{
			++Whips;
			WhipAt.Add(FString::Printf(TEXT("%s (%.0f deg/s)"), *At(Now), Turn));
		}
		if (FMath::Abs(Now.Fov - Before.Fov) > Limits.FovStepDeg)
		{
			++FovJumps;
			FovAt.Add(FString::Printf(TEXT("%s (%.1f to %.1f)"), *At(Now), Before.Fov, Now.Fov));
		}
	}
	TArray<FVector> ZigCm, ZigDeg;
	ThirdDifferences(Samples, ZigCm, ZigDeg);
	const TArray<bool> ShakeCm = ZigZag(ZigCm, Limits.JitterCm), ShakeDeg = ZigZag(ZigDeg, Limits.JitterDeg);
	for (int32 Index = 0; Index < Samples.Num(); ++Index)
	{
		if (ShakeCm[Index] || ShakeDeg[Index])
		{
			++Jitter;
			JitterAt.Add(FString::Printf(TEXT("%s (%.2f cm, %.2f deg)"), *At(Samples[Index]), ZigCm[Index].Size() / 8.0, ZigDeg[Index].Size() / 8.0));
		}
	}
	const double PlayerHeight = Median(Heights);
	const double Distance = Median(Distances);
	double Lag = 0.0;
	for (const double Each : Distances)
	{
		Lag = FMath::Max(Lag, FMath::Abs(Each - Distance));
	}
	for (int32 Target = 0; Target < TargetNames.Num(); ++Target)
	{
		int32 OnScreen = 0, Seen = 0;
		TMap<FString, int32> Blockers;
		for (const FSample& Sample : Samples)
		{
			const ESeen Each = Sample.Targets.IsValidIndex(Target) ? Sample.Targets[Target] : ESeen::OffScreen;
			OnScreen += Each != ESeen::OffScreen ? 1 : 0;
			Seen += Each == ESeen::Seen ? 1 : 0;
			if (Each == ESeen::Hidden && Sample.Blockers.IsValidIndex(Target) && !Sample.Blockers[Target].IsEmpty())
			{
				++Blockers.FindOrAdd(Sample.Blockers[Target]);
			}
		}
		Blockers.ValueSort(TGreater<int32>());
		const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("target"), TargetNames[Target]);
		Row->SetNumberField(TEXT("onScreen"), Round(Samples.Num() ? static_cast<double>(OnScreen) / Samples.Num() : 0.0, 100.0));
		Row->SetNumberField(TEXT("seen"), Round(Samples.Num() ? static_cast<double>(Seen) / Samples.Num() : 0.0, 100.0));
		if (!Blockers.IsEmpty())
		{
			Row->SetStringField(TEXT("blockedBy"), Blockers.begin()->Key);  // what hides it most often
		}
		TargetRows.Add(MakeShared<FJsonValueObject>(Row));
		if (Seen * 2 < Samples.Num())
		{
			Finding(Notes, TEXT("target_out_of_frame"), 1, FString::Printf(TEXT("%s is seen in %d of %d samples: a fight with it is mostly off camera."), *TargetNames[Target], Seen, Samples.Num()), {TargetNames[Target]});
		}
	}
	Finding(Problems, TEXT("occluded"), Hidden, FString::Printf(TEXT("Stretches of %.2f s or more with every sight line to the player blocked."), Limits.HiddenSeconds), HiddenAt);
	Finding(Problems, TEXT("clipping"), Clipped, TEXT("Samples with the camera's near plane inside blocking geometry: the view cuts into walls."), ClipAt);
	Finding(Problems, TEXT("lost_player"), Lost, FString::Printf(TEXT("Samples with the player outside the middle %.0f%% of the frame, or behind the camera."), Limits.SafeFrame * 100.0), LostAt);
	Finding(Problems, TEXT("pop"), Pops, FString::Printf(TEXT("Steps in which the camera jumped more than %.0f cm beyond the player's own move."), Limits.PopCm), PopAt);
	Finding(Problems, TEXT("jitter"), Jitter, FString::Printf(TEXT("Steps with a step-to-step zig-zag over %.2f cm or %.2f degrees."), Limits.JitterCm, Limits.JitterDeg), JitterAt);
	Finding(Problems, TEXT("whip"), Whips, FString::Printf(TEXT("Steps turning faster than %.0f degrees a second: hard to watch."), Limits.MaxTurnDegS), WhipAt);
	Finding(Problems, TEXT("fov_jump"), FovJumps, FString::Printf(TEXT("Steps where the field of view jumped more than %.1f degrees."), Limits.FovStepDeg), FovAt);
	Finding(Notes, TEXT("brief_occlusion"), Brief, TEXT("Short hidden stretches: something passed between the camera and the player."), BriefAt);
	Finding(Notes, TEXT("roll"), Rolled, FString::Printf(TEXT("Samples with the horizon rolled more than half a degree (most %.1f)."), MaxRoll));
	Finding(Notes, TEXT("player_small"), PlayerHeight < Limits.PlayerScreenHeight * 0.5 ? 1 : 0, FString::Printf(TEXT("The player fills %.0f%% of the frame height."), PlayerHeight * 100.0));
	Finding(Notes, TEXT("pawn_still"), Samples.Num() > 1 && Travel < 50.0 ? 1 : 0, FString::Printf(TEXT("The player moved %.0f cm in the probe (movement off, or boxed in): the camera was seen only standing."), Travel));
	Finding(Notes, TEXT("player_large"), PlayerHeight > Limits.PlayerScreenHeight * 2.0 ? 1 : 0, FString::Printf(TEXT("The player fills %.0f%% of the frame height."), PlayerHeight * 100.0));

	const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetStringField(TEXT("verdict"), Problems.IsEmpty() ? TEXT("ok") : TEXT("problems"));
	Out->SetArrayField(TEXT("problems"), Problems);
	Out->SetArrayField(TEXT("notes"), Notes);
	Out->SetNumberField(TEXT("samples"), Samples.Num());
	Out->SetNumberField(TEXT("seconds"), Round(Samples.Num() ? Samples.Last().Time - Samples[0].Time : 0.0, 100.0));
	Out->SetNumberField(TEXT("distanceCm"), Round(Distance, 10.0));
	Out->SetNumberField(TEXT("lagCm"), Round(Lag, 10.0));
	Out->SetNumberField(TEXT("playerScreenHeight"), Round(PlayerHeight, 1000.0));
	Out->SetNumberField(TEXT("hiddenSamples"), HiddenFrames);
	Out->SetNumberField(TEXT("pawnTravelCm"), Round(Travel, 1.0));
	Out->SetNumberField(TEXT("maxTurnDegS"), Round(MaxTurn, 10.0));
	Out->SetArrayField(TEXT("targets"), TargetRows);
	return Out;
}

double Score(const TSharedPtr<FJsonObject>& Measured)
{
	double Out = 0.0;
	for (const TSharedPtr<FJsonValue>& Row : Measured->GetArrayField(TEXT("problems")))
	{
		const FString Check = Row->AsObject()->GetStringField(TEXT("check"));
		const double Weight = Check == TEXT("clipping") || Check == TEXT("pop") || Check == TEXT("lost_player") ? 3.0 : 1.0;
		Out += Weight * Row->AsObject()->GetNumberField(TEXT("count"));
	}
	Out += 0.25 * Measured->GetNumberField(TEXT("hiddenSamples"));
	for (const TSharedPtr<FJsonValue>& Row : Measured->GetArrayField(TEXT("targets")))
	{
		Out += 10.0 * (1.0 - Row->AsObject()->GetNumberField(TEXT("seen")));
	}
	return Out;
}
} // namespace McpGameCamera
