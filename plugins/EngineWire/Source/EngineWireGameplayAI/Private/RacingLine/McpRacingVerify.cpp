// Copyright (c) 2025 EngineWire Contributors
//
// manage_ai verify_racing_line: whether a car can drive a racing line round a closed track, and how far it is from the
// best one. The track is read with its walls (McpRacingTrack); the line judged is a stored one (a line actor, or the
// one plan_racing_line made for the track), else the minimum-curvature line itself. A stored line is found again along
// each centre sample's normal, so it is judged against the track as the level has it now: where it leaves the space
// the car's centre may use (off_track), where it crosses itself, where its stored speeds pass what the tyres hold on its
// own curves (overspeed: an autopilot carrying them slides off), and whether its lap is within tolerance of the best.

#include "RacingLine/McpRacingTrack.h"

#include "Components/SplineComponent.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "EngineUtils.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "HAL/PlatformTime.h"
#include "Foundation/McpCapabilityPrincipal.h"

namespace McpRacingActions
{
namespace
{
TSharedPtr<FJsonObject> Spot(const FVector& At)
{
	using namespace McpRacingTrack;
	const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetNumberField(TEXT("x"), FMath::RoundToDouble(At.X));
	Out->SetNumberField(TEXT("y"), FMath::RoundToDouble(At.Y));
	Out->SetNumberField(TEXT("z"), FMath::RoundToDouble(At.Z));
	return Out;
}

void Add(TArray<TSharedPtr<FJsonValue>>& Problems, const TCHAR* Check, int32 Count, const FString& Text, const McpRacingTrack::FRead& Track, const TArray<int32>& Samples)
{
	using namespace McpRacingTrack;
	const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetStringField(TEXT("check"), Check);
	Out->SetNumberField(TEXT("samples"), Count);
	Out->SetStringField(TEXT("text"), Text);
	TArray<TSharedPtr<FJsonValue>> At;
	for (int32 Index = 0; Index < Samples.Num() && Index < 64; ++Index)
	{
		const int32 I = Samples[Index];
		At.Add(MakeShared<FJsonValueObject>(Spot(FVector(Track.Track.Centre[I], Track.Z[I]))));
	}
	Out->SetArrayField(TEXT("at"), At);
	Problems.Add(MakeShared<FJsonValueObject>(Out));
}

// Where the stored line crosses each centre sample's normal (the crossing nearest the centre); false where it does not
// within Reach.
bool Offsets(const McpRacingTrack::FRead& Track, const TArray<FVector>& Stored, double Reach, TArray<double>& Out, TArray<int32>& Missing)
{
	const TArray<FVector2D> Normal = McpRacingLine::Normals(Track.Track.Centre);
	const int32 M = Stored.Num();
	Out.SetNum(Track.Track.Centre.Num());
	for (int32 I = 0; I < Out.Num(); ++I)
	{
		const FVector2D C = Track.Track.Centre[I], D = Normal[I];
		double Best = TNumericLimits<double>::Max();
		for (int32 J = 0; J < M; ++J)
		{
			const FVector2D A(Stored[J]), B(Stored[(J + 1) % M]);
			const FVector2D E = B - A;
			const double Den = McpRacingLine::Cross(D, E);
			if (FMath::Abs(Den) < 1e-9)
			{
				continue;
			}
			const double T = McpRacingLine::Cross(A - C, E) / Den, U = McpRacingLine::Cross(A - C, D) / Den;
			if (U >= -1e-9 && U <= 1.0 + 1e-9 && FMath::Abs(T) < FMath::Abs(Best))
			{
				Best = T;
			}
		}
		if (FMath::Abs(Best) > Reach)
		{
			Missing.Add(I);
			Best = 0.0;
		}
		Out[I] = Best;
	}
	return Missing.Num() == 0;
}
} // namespace

bool Judge(UWorld* World, const TSharedPtr<FJsonObject>& Payload, FJudged& Out)
{
	using namespace McpRacingTrack;
	const double Began = FPlatformTime::Seconds();
	USplineComponent* Spline = Centre(World, GetJsonStringField(Payload, TEXT("track")), Out.ErrorCode, Out.Message);
	if (!Spline)
	{
		return false;
	}
	const FRead Track = Read(World, Spline, Options(Payload));
	const McpRacingLine::FCar Car = McpRacingTrack::Car(Payload);
	McpRacingLine::FLine Best = McpRacingLine::Solve(Track.Track);
	McpRacingLine::Profile(Best, Car);

	// The line judged: the one named, else the one plan_racing_line made for this track, else the best line itself.
	FString LineName = GetJsonStringField(Payload, TEXT("line"));
	const AActor* LineActor = LineName.IsEmpty() ? nullptr : FindActorByNameInWorldForMcp(World, LineName, false);
	if (!LineName.IsEmpty() && !LineActor)
	{
		Out.ErrorCode = TEXT("ACTOR_NOT_FOUND");
		Out.Message = FString::Printf(TEXT("line names '%s', which is no actor in the level."), *LineName);
		return false;
	}
	if (!LineActor)
	{
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(*It))
			{
				continue;
			}
			if (It->ActorHasTag(McpRacingStore::LineTag) && It->GetActorLabel() == TEXT("RacingLine_") + Track.Name)
			{
				LineActor = *It;
				break;
			}
		}
	}
	TArray<TSharedPtr<FJsonValue>> Problems;
	if (Track.NarrowCount)
	{
		Add(Problems, TEXT("narrow"), Track.NarrowCount, FString::Printf(TEXT("At %d sample(s) the car (with its margin) does not fit between the walls, so it hits one whatever line it takes."), Track.NarrowCount), Track, Track.Narrow);
	}
	McpRacingLine::FLine Judged = Best;
	TArray<FVector> Points;
	TArray<double> Speeds;
	if (LineActor)
	{
		if (!McpRacingStore::Read(LineActor, Points, Speeds, Out.Message))
		{
			Out.ErrorCode = TEXT("NOT_A_RACING_LINE");
			return false;
		}
		TArray<double> Offset;
		TArray<int32> Missing;
		double Reach = 0.0;
		for (const double Half : Track.HalfWidth)
		{
			Reach = FMath::Max(Reach, 2.0 * Half + 500.0);
		}
		Offsets(Track, Points, Reach, Offset, Missing);
		Judged = McpRacingLine::Through(Track.Track, Offset);
		McpRacingLine::Profile(Judged, Car);
		TArray<int32> Off = Missing;
		for (int32 I = 0; I < Offset.Num(); ++I)
		{
			if (!Missing.Contains(I) && (Offset[I] > Track.Track.Left[I] + 1.0 || Offset[I] < -Track.Track.Right[I] - 1.0))
			{
				Off.Add(I);
			}
		}
		if (Off.Num())
		{
			Add(Problems, TEXT("off_track"), Off.Num(), FString::Printf(TEXT("At %d sample(s) the line leaves the space the car's centre may use (past the road's edge, or into a wall less the car's half width and margin)%s."),
				Off.Num(), Missing.Num() ? *FString::Printf(TEXT(", %d of them where it does not pass at all"), Missing.Num()) : TEXT("")), Track, Off);
		}
		int32 A = 0, B = 0;
		TArray<FVector2D> Flat;
		for (const FVector& Point : Points)
		{
			Flat.Add(FVector2D(Point));
		}
		if (McpRacingLine::Crosses(Flat, A, B))
		{
			Add(Problems, TEXT("crosses"), 1, FString::Printf(TEXT("The line crosses itself between its points %d and %d."), A, B), Track, {});
		}
		if (Speeds.Num() == Points.Num())
		{
			TArray<int32> Over;
			for (int32 I = 0; I < Judged.Points.Num(); ++I)
			{
				int32 Near = 0;
				double NearDist = TNumericLimits<double>::Max();
				for (int32 J = 0; J < Points.Num(); ++J)
				{
					const double Dist = FVector2D::DistSquared(FVector2D(Points[J]), Judged.Points[I]);
					if (Dist < NearDist)
					{
						NearDist = Dist;
						Near = J;
					}
				}
				if (Speeds[Near] > 1.03 * Judged.Speed[I] + 50.0)
				{
					Over.Add(I);
				}
			}
			if (Over.Num())
			{
				Add(Problems, TEXT("overspeed"), Over.Num(), FString::Printf(TEXT("At %d sample(s) the line's stored speeds pass what the tyres hold on its own curves for this car (an autopilot carrying them slides wide): plan_racing_line again for this car."), Over.Num()), Track, Over);
			}
		}
	}
	else
	{
		// The best line itself: kept inside the walls by the solve, but an offset line can still loop over itself on a
		// hairpin tighter than its offset.
		int32 A = 0, B = 0;
		if (McpRacingLine::Crosses(Best.Points, A, B))
		{
			Add(Problems, TEXT("crosses"), 1, FString::Printf(TEXT("The best line crosses itself between its points %d and %d (a hairpin tighter than the space the car may use: a smaller sampleCm or carWidthCm, or a wider track, fits)."), A, B), Track, {});
		}
	}
	const double Tolerance = FMath::Max(0.0, GetJsonNumberField(Payload, TEXT("tolerancePercent"), 3.0));
	const double Gap = Best.LapSeconds > 0.0 ? 100.0 * (Judged.LapSeconds - Best.LapSeconds) / Best.LapSeconds : 0.0;
	if (LineActor && Gap > Tolerance)
	{
		Add(Problems, TEXT("slow"), 1, FString::Printf(TEXT("The lap takes %.2f s, %.1f%% longer than the best line's %.2f s (tolerancePercent %.1f)."), Judged.LapSeconds, Gap, Best.LapSeconds, Tolerance), Track, {});
	}

	int32 Slowest = 0;
	for (int32 I = 1; I < Judged.Speed.Num(); ++I)
	{
		Slowest = Judged.Speed[I] < Judged.Speed[Slowest] ? I : Slowest;
	}
	const TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	Out.bOk = Problems.Num() == 0;
	Result->SetStringField(TEXT("verdict"), Out.bOk ? TEXT("ok") : TEXT("problems"));
	Result->SetArrayField(TEXT("problems"), Problems);
	Result->SetStringField(TEXT("track"), Track.Name);
	Result->SetStringField(TEXT("judged"), LineActor ? LineActor->GetActorLabel() : FString(TEXT("best")));
	Result->SetNumberField(TEXT("lapSeconds"), FMath::RoundToDouble(Judged.LapSeconds * 1000.0) / 1000.0);
	Result->SetNumberField(TEXT("bestLapSeconds"), FMath::RoundToDouble(Best.LapSeconds * 1000.0) / 1000.0);
	Result->SetNumberField(TEXT("gapPercent"), FMath::RoundToDouble(Gap * 100.0) / 100.0);
	Result->SetNumberField(TEXT("lengthCm"), FMath::RoundToDouble(Judged.LengthCm));
	Result->SetNumberField(TEXT("centreLengthCm"), FMath::RoundToDouble(Spline->GetSplineLength()));
	if (Judged.Speed.Num())
	{
		Result->SetNumberField(TEXT("minSpeedKmh"), FMath::RoundToDouble(Judged.Speed[Slowest] * 0.36) / 10.0);
		Result->SetObjectField(TEXT("minSpeedAt"), Spot(At(Track, Judged, Slowest)));
		Result->SetNumberField(TEXT("topSpeedKmh"), FMath::RoundToDouble(FMath::Max(Judged.Speed) * 0.36) / 10.0);
	}
	Result->SetNumberField(TEXT("energy"), Judged.Energy);
	Result->SetNumberField(TEXT("bestEnergy"), Best.Energy);
	Result->SetNumberField(TEXT("iterations"), Best.Iterations);
	Result->SetNumberField(TEXT("samples"), Track.Track.Centre.Num());
	Result->SetNumberField(TEXT("sampleCm"), FMath::RoundToDouble(Track.SampleCm * 10.0) / 10.0);
	Result->SetNumberField(TEXT("walledSamples"), Track.WalledCount);
	Result->SetNumberField(TEXT("ms"), FMath::RoundToDouble((FPlatformTime::Seconds() - Began) * 1000.0));
	Out.Result = Result;
	Out.Message = Out.bOk
		? FString::Printf(TEXT("%s: a %.2f s lap (best %.2f s), %.0f to %.0f km/h, on the track all the way."), LineActor ? *LineActor->GetActorLabel() : TEXT("The best line"),
			Judged.LapSeconds, Best.LapSeconds, Judged.Speed.Num() ? Judged.Speed[Slowest] * 0.036 : 0.0, Judged.Speed.Num() ? FMath::Max(Judged.Speed) * 0.036 : 0.0)
		: FString::Printf(TEXT("%d problem(s) on %s; lap %.2f s against the best %.2f s."), Problems.Num(), LineActor ? *LineActor->GetActorLabel() : *Track.Name, Judged.LapSeconds, Best.LapSeconds);
	return true;
}

bool HandleVerifyRacingLine(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
	TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	UWorld* World = McpHandlerUtils::GetEditorWorld();
	if (!World)
	{
		Bridge.SendAutomationError(Socket, RequestId, TEXT("No editor level is open."), TEXT("NO_WORLD"));
		return true;
	}
	FJudged Judged;
	if (!Judge(World, Payload, Judged))
	{
		Bridge.SendAutomationError(Socket, RequestId, Judged.Message, Judged.ErrorCode);
		return true;
	}
	Bridge.SendAutomationResponse(Socket, RequestId, true, Judged.Message, Judged.Result);
	return true;
}
} // namespace McpRacingActions
