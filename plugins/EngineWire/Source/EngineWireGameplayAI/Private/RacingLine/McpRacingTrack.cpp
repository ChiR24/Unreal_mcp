// Copyright (c) 2025 EngineWire Contributors

#include "RacingLine/McpRacingTrack.h"

#include "Components/SplineComponent.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "GameFramework/Pawn.h"

namespace McpRacingTrack
{
USplineComponent* Centre(UWorld* World, const FString& ActorName, FString& Code, FString& Error)
{
	AActor* Actor = ActorName.IsEmpty() ? nullptr : FindActorByNameInWorldForMcp(World, ActorName, false);
	if (!Actor)
	{
		Code = TEXT("ACTOR_NOT_FOUND");
		Error = ActorName.IsEmpty() ? FString(TEXT("track is required: the actor whose spline runs down the middle of the track."))
			: FString::Printf(TEXT("track names '%s', which is no actor in the level."), *ActorName);
		return nullptr;
	}
	USplineComponent* Spline = Actor->FindComponentByClass<USplineComponent>();
	if (!Spline || Spline->GetNumberOfSplinePoints() < 3)
	{
		Code = TEXT("NO_SPLINE");
		Error = FString::Printf(TEXT("%s has no spline of 3 or more points to be the track's centre."), *Actor->GetActorLabel());
		return nullptr;
	}
	if (!Spline->IsClosedLoop())
	{
		Code = TEXT("NOT_A_LOOP");
		Error = FString::Printf(TEXT("%s's spline is not a closed loop: a racing line is the line round a closed track (turn on Closed Loop)."), *Actor->GetActorLabel());
		return nullptr;
	}
	// The flag alone is not the loop: its curves join the last point to the first only once the spline is rebuilt, and
	// a track whose flag was written without that ended at its last point, the line planned with its closing span cut.
	if (Spline->GetNumberOfSplineSegments() < Spline->GetNumberOfSplinePoints())
	{
		Code = TEXT("NOT_A_LOOP");
		Error = FString::Printf(TEXT("%s's spline is marked Closed Loop but its curve still ends at its last point (the flag was set without the spline being rebuilt): set Closed Loop again so the spline updates."), *Actor->GetActorLabel());
		return nullptr;
	}
	return Spline;
}

FOptions Options(const TSharedPtr<FJsonObject>& Payload)
{
	FOptions Out;
	Out.SampleCm = FMath::Clamp(GetJsonNumberField(Payload, TEXT("sampleCm"), Out.SampleCm), 25.0, 2000.0);
	Out.WidthCm = FMath::Clamp(GetJsonNumberField(Payload, TEXT("widthCm"), Out.WidthCm), 50.0, 100000.0);
	Out.CarWidthCm = FMath::Clamp(GetJsonNumberField(Payload, TEXT("carWidthCm"), Out.CarWidthCm), 0.0, 2000.0);
	Out.MarginCm = FMath::Clamp(GetJsonNumberField(Payload, TEXT("marginCm"), Out.MarginCm), 0.0, 1000.0);
	return Out;
}

namespace
{
// A [[km/h, g], ...] table as (cm/s, cm/s2) rows rising in speed.
TArray<FVector2D> GTable(const TSharedPtr<FJsonObject>& From, const TCHAR* Field)
{
	constexpr double G = 980.665;
	TArray<FVector2D> Out;
	const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
	if (From.IsValid() && From->TryGetArrayField(Field, Rows))
	{
		for (const TSharedPtr<FJsonValue>& Row : *Rows)
		{
			const TArray<TSharedPtr<FJsonValue>>* Pair = nullptr;
			if (Row->TryGetArray(Pair) && Pair->Num() == 2 && (*Pair)[1]->AsNumber() > 0.0)
			{
				Out.Emplace((*Pair)[0]->AsNumber() / 0.036, (*Pair)[1]->AsNumber() * G);
			}
		}
	}
	Out.Sort([](const FVector2D& A, const FVector2D& B) { return A.X < B.X; });
	return Out;
}
} // namespace

McpRacingLine::FCar Car(const TSharedPtr<FJsonObject>& Payload)
{
	// The car is either given figure by figure (gripG, accelG, brakeG, topSpeedKmh) or as the car measure_racing_car
	// measured (car: its figures plus its accel and brake tables), which wins where both are given.
	constexpr double G = 980.665;
	const TSharedPtr<FJsonObject>* Measured = nullptr;
	const TSharedPtr<FJsonObject> From = Payload->TryGetObjectField(TEXT("car"), Measured) && Measured ? *Measured : Payload;
	McpRacingLine::FCar Out;
	// A measured car's grip is the most its tyres held before they slid; a driver that tracks a line needs some of it in
	// hand, so the profile uses 90% of a measured car's grip and braking unless gripUse says otherwise.
	const double Share = FMath::Clamp(GetJsonNumberField(Payload, TEXT("gripUse"), From == Payload ? 1.0 : 0.9), 0.1, 1.0);
	Out.LateralGrip = FMath::Clamp(GetJsonNumberField(From, TEXT("gripG"), GetJsonNumberField(Payload, TEXT("gripG"), 1.0)), 0.05, 10.0) * G * Share;
	Out.Accel = FMath::Clamp(GetJsonNumberField(From, TEXT("accelG"), GetJsonNumberField(Payload, TEXT("accelG"), 0.5)), 0.01, 10.0) * G;
	Out.Brake = FMath::Clamp(GetJsonNumberField(From, TEXT("brakeG"), GetJsonNumberField(Payload, TEXT("brakeG"), 1.0)), 0.01, 10.0) * G * Share;
	Out.TopSpeed = FMath::Clamp(GetJsonNumberField(From, TEXT("topSpeedKmh"), GetJsonNumberField(Payload, TEXT("topSpeedKmh"), 220.0)), 5.0, 2000.0) / 0.036;
	Out.AccelBySpeed = GTable(From, TEXT("accel"));
	Out.BrakeBySpeed = GTable(From, TEXT("brake"));
	Out.CoastBySpeed = GTable(From, TEXT("coast"));
	for (FVector2D& Row : Out.BrakeBySpeed)
	{
		Row.Y *= Share;
	}
	return Out;
}

FRead Read(UWorld* World, USplineComponent* Spline, const FOptions& Options)
{
	FRead Out;
	Out.Name = Spline->GetOwner()->GetActorLabel();
	const double Length = Spline->GetSplineLength();
	// The solve is O(N) per conjugate-gradient step on the game thread: a long track is sampled more coarsely than asked
	// rather than holding the editor (sampleCm answers the spacing used).
	const int32 N = FMath::Clamp(FMath::RoundToInt(Length / Options.SampleCm), 8, 4000);
	Out.SampleCm = Length / N;
	FCollisionQueryParams Params(SCENE_QUERY_STAT(McpRacingTrack), false);
	Params.AddIgnoredActor(Spline->GetOwner());
	for (TActorIterator<APawn> It(World); It; ++It)
	{
		Params.AddIgnoredActor(*It);
	}
	const double CarHalf = 0.5 * Options.CarWidthCm + Options.MarginCm;
	for (int32 I = 0; I < N; ++I)
	{
		const double Distance = Length * I / N;
		const FVector P = Spline->GetLocationAtDistanceAlongSpline(Distance, ESplineCoordinateSpace::World);
		const double Half = 0.5 * Options.WidthCm * FMath::Max(0.0, Spline->GetScaleAtDistanceAlongSpline(Distance).Y);
		Out.Track.Centre.Add(FVector2D(P));
		Out.Z.Add(P.Z);
		Out.HalfWidth.Add(Half);
	}
	const TArray<FVector2D> Normal = McpRacingLine::Normals(Out.Track.Centre);
	for (int32 I = 0; I < N; ++I)
	{
		const FVector From(Out.Track.Centre[I], Out.Z[I] + Options.CarHeightCm);
		double Side[2];
		bool bWalled = false;
		for (int32 K = 0; K < 2; ++K)
		{
			const FVector Way = FVector(Normal[I] * (K == 0 ? 1.0 : -1.0), 0.0);
			FHitResult Hit;
			Side[K] = Out.HalfWidth[I];
			if (World->LineTraceSingleByChannel(Hit, From, From + Way * Out.HalfWidth[I], ECC_WorldStatic, Params) && Hit.bBlockingHit)
			{
				Side[K] = Hit.Distance;
				bWalled = true;
			}
		}
		double Left = Side[0] - CarHalf, Right = Side[1] - CarHalf;
		if (Left + Right < 0.0)
		{
			// No room for the car: the line is held midway between the walls.
			Left = 0.5 * (Left - Right);
			Right = -Left;
			if (Out.Narrow.Num() < 64)
			{
				Out.Narrow.Add(I);
			}
			++Out.NarrowCount;
		}
		if (bWalled)
		{
			if (Out.Walled.Num() < 64)
			{
				Out.Walled.Add(I);
			}
			++Out.WalledCount;
		}
		Out.Track.Left.Add(Left);
		Out.Track.Right.Add(Right);
	}
	return Out;
}
} // namespace McpRacingTrack
