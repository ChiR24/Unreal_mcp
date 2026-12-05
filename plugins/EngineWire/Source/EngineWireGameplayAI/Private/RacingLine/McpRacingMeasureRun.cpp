// Copyright (c) 2025 EngineWire Contributors
//
// measure_racing_car's test programme, one frame at a time, and the fits it answers with.

#include "RacingLine/McpRacingMeasure.h"
#include "RacingLine/McpRacingLine.h"

#include "Components/PrimitiveComponent.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"

namespace McpRacingMeasure
{
namespace
{
constexpr double G = 980.665;
constexpr double BinCm = 250.0;  // 9 km/h speed bins
constexpr double SettleSeconds = 1.5;

TArray<TSharedPtr<FJsonValue>> Rows(const TArray<FVector2D>& Table, double Scale)
{
	TArray<TSharedPtr<FJsonValue>> Out;
	for (const FVector2D& Row : Table)
	{
		Out.Add(MakeShared<FJsonValueArray>(TArray<TSharedPtr<FJsonValue>>{
			MakeShared<FJsonValueNumber>(FMath::RoundToDouble(Row.X * 0.036 * 10.0) / 10.0),
			MakeShared<FJsonValueNumber>(FMath::RoundToDouble(Row.Y * Scale * 10000.0) / 10000.0)}));
	}
	return Out;
}

// Speed a run had Seconds before its last sample.
double SpeedAgo(const TArray<FVector2D>& Run, double Seconds)
{
	for (int32 I = Run.Num() - 1; I >= 0; --I)
	{
		if (Run.Last().X - Run[I].X >= Seconds)
		{
			return Run[I].Y;
		}
	}
	return -1.0;
}
} // namespace

void FRun::Begin(EStage Then)
{
	Stage = EStage::Settle;
	Next = Then;
	StageAt = World->GetTimeSeconds();
	LastAt = -1.0;
}

bool FRun::Tick()
{
	if (Stage == EStage::Done)
	{
		return false;
	}
	UWorld* In = World.Get();
	APawn* Pawn = Car.Get();
	UPrimitiveComponent* Chassis = Body.Get();
	if (!In || !Pawn || !Chassis || !Movement.IsValid() || !Pad.IsValid())
	{
		Error = TEXT("Play stopped, or the car or the test pad went, before the measurement finished.");
		Finish();
		return false;
	}
	const double Now = In->GetTimeSeconds(), T = Now - StageAt;
	const FVector Velocity = Chassis->GetPhysicsLinearVelocity(), Here = Pawn->GetActorLocation();
	const double V = Velocity | Pawn->GetActorForwardVector(), Ground = FVector2D(Velocity).Size();
	// Lateral acceleration is ground speed times the turn rate of the velocity (the course), not of the body: a car
	// that slides or spins turns its body faster than its path.
	const double Course = FMath::Atan2(Velocity.Y, Velocity.X);
	if (LastAt >= 0.0 && Now > LastAt && Ground > 100.0)
	{
		CourseRate = FMath::UnwindRadians(Course - LastCourse) / (Now - LastAt);
	}
	LastAt = Now;
	LastCourse = Course;
	const double Lateral_ = Ground * FMath::Abs(CourseRate);
	const double Slip = FMath::Abs(FMath::UnwindRadians(FMath::DegreesToRadians(Pawn->GetActorRotation().Yaw) - Course));
	const double FromCentre = FVector2D(Here - PadTop).Size();
	// A teleport of a moving car can come back overwritten by the physics step that was already running (async
	// physics hands the game thread its pre-teleport pose): while settling, a car not where it was put is put there again.
	const bool bMisplaced = Stage == EStage::Settle && FVector::Dist(Here, PlacedAt) > 500.0;
	if (bMisplaced && Placings < 30)
	{
		Place(PlacedAt.X - PadTop.X, PlacedAt.Y - PadTop.Y);
		StageAt = Now;
		return true;
	}
	const bool bFell = Here.Z < PadTop.Z - 1000.0 && (Stage != EStage::Settle || bMisplaced);
	if (bFell || FPlatformTime::Seconds() > WallDeadline)
	{
		Error = bFell ? TEXT("The car fell off the test pad.") : TEXT("The measurement ran out of time.");
		Finish();
		return false;
	}
	switch (Stage)
	{
	case EStage::Settle:
		// Held by the handbrake: a Chaos vehicle that reverses as it brakes (bReverseAsBrake) takes the brake at a
		// standstill as reverse and backs away.
		Drive(0.f, 0.f, 0.f);
		Input(Movement.Get(), TEXT("SetHandbrakeInput"), 1.f);
		if (T >= SettleSeconds)
		{
			Stage = Next;
			StageAt = Now;
		}
		break;
	case EStage::Accel:
	{
		Drive(1.f, 0.f, 0.f);
		AccelRun.Emplace(T, V);
		Top = FMath::Max(Top, V);
		const double Ago = SpeedAgo(AccelRun, 4.0);
		const double Room = PadTop.X + PadHalf - 3000.0 - Here.X, Stop = V * V / (2.0 * 0.5 * G);
		bTopReached = T > 8.0 && Ago > 0.0 && V < Ago * 1.01;
		if (bTopReached || Room < Stop || T > 60.0)
		{
			AccelEnd = bTopReached ? TEXT("top speed") : Room < Stop ? TEXT("end of the pad") : TEXT("time");
			Stage = EStage::Coast;
			StageAt = Now;
		}
		break;
	}
	case EStage::Coast:
	{
		Drive(0.f, 0.f, 0.f);
		CoastRun.Emplace(T, V);
		const double Room = PadTop.X + PadHalf - 3000.0 - Here.X, Stop = V * V / (2.0 * 0.5 * G);
		if (V < 0.5 * Top || Room < Stop || T > 40.0)
		{
			CoastEnd = V < 0.5 * Top ? TEXT("half speed") : Room < Stop ? TEXT("end of the pad") : TEXT("time");
			Stage = EStage::Brake;
			StageAt = Now;
		}
		break;
	}
	case EStage::Brake:
		Drive(0.f, 1.f, 0.f);
		BrakeRun.Emplace(T, V);
		if (V < 100.0 || T > 30.0)
		{
			Place(0.0, 0.0);
			Begin(EStage::Grip);
		}
		break;
	case EStage::Grip:
	{
		// A fixed half lock and a slow speed ramp: the circle tightens the car's lateral acceleration until the tyres give.
		const double Want = 300.0 + 50.0 * T;
		Drive(FMath::Clamp(static_cast<float>((Want - V) / 300.0 + 0.15), 0.f, 1.f), 0.f, 0.5f);
		Lateral.Emplace(T, Lateral_);
		const double Now1 = McpRacingLine::SustainedPeak(Lateral, 1.0);
		if (Now1 > Peak * 1.005)
		{
			Peak = Now1;
			PeakAt = T;
		}
		const bool bSliding = T > 3.0 && Slip > FMath::DegreesToRadians(15.0);
		if (bSliding || (T > 10.0 && T - PeakAt > 4.0) || T > 90.0 || V > 0.95 * Top || FromCentre > PadHalf - 5000.0)
		{
			GripEnd = bSliding ? TEXT("slide") : T - PeakAt > 4.0 ? TEXT("peak") : FromCentre > PadHalf - 5000.0 ? TEXT("end of the pad") : TEXT("speed");
			Grip = Peak;
			Place(0.0, 0.0);
			Begin(EStage::Map);
		}
		break;
	}
	case EStage::Map:
	{
		// Up through the speeds holding half the grip: the steering each speed needs for that, and the curvature it gave.
		const double Want = FMath::Min(300.0 + 100.0 * T, 0.9 * Top);
		const double Curvature = Ground > 200.0 ? FMath::Abs(CourseRate) / Ground : 0.0;
		if (Ground > 200.0 && T > 1.0)
		{
			const double Measured = Curvature / FMath::Max(1e-3, Shape.Apply(Steer));
			Gain = Gain > 0.0 ? FMath::Lerp(Gain, Measured, 0.05) : Measured;
			Gains.Emplace(Ground, Measured);
		}
		const double Asked = Gain > 0.0 ? 0.5 * Grip / (FMath::Max(Ground, 200.0) * FMath::Max(Ground, 200.0) * Gain) : 0.04;
		const double Input = Undo[FMath::Clamp(FMath::RoundToInt(FMath::Clamp(Asked, 0.0, 1.0) * 200.0), 0, 200)];
		Steer = FMath::Clamp(FMath::Lerp(Steer, Input, 0.1), 0.02, 1.0);
		Drive(FMath::Clamp(static_cast<float>((Want - V) / 300.0 + 0.15), 0.f, 1.f), 0.f, static_cast<float>(Steer));
		if ((V >= 0.88 * Top && T > 5.0) || T > 120.0 || FromCentre > PadHalf - 5000.0)
		{
			MapEnd = V >= 0.88 * Top ? TEXT("speed") : T > 120.0 ? TEXT("time") : TEXT("end of the pad");
			Finish();
			return false;
		}
		break;
	}
	default:
		break;
	}
	return true;
}

TSharedPtr<FJsonObject> FRun::Report() const
{
	using namespace McpRacingLine;
	const TArray<FVector2D> Accel = RateBySpeed(AccelRun, BinCm, false);
	TArray<FVector2D> Brake = RateBySpeed(BrakeRun, BinCm, true);
	// The road load over every speed from the coast-down's fit, and the braking above where the full stop began: the
	// brakes' own force is the same there, the road load grows.
	const FVector2D Load = FitRoadLoad(RateBySpeed(CoastRun, BinCm, true));
	const auto LoadAt = [&Load](double Speed) { return FMath::Max(0.0, Load.X + Load.Y * Speed * Speed); };
	TArray<FVector2D> Coast;
	for (const FVector2D& Row : Accel)
	{
		Coast.Emplace(Row.X, LoadAt(Row.X));
	}
	// brakeG is the median of the measured rows only, not of those carried on past them below.
	TArray<double> Brakes;
	for (const FVector2D& Row : Brake)
	{
		Brakes.Add(Row.Y);
	}
	Brakes.Sort();
	if (Brake.Num() > 0 && CoastRun.Num() > 0)
	{
		const FVector2D Last = Brake.Last();
		for (double Speed = Last.X + BinCm; Speed <= Top + BinCm; Speed += BinCm)
		{
			Brake.Emplace(Speed, Last.Y + LoadAt(Speed) - LoadAt(Last.X));
		}
	}
	const TArray<FVector2D> Steering = MedianBySpeed(Gains, BinCm, 5);
	const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	double MaxAccel = 0.0;
	for (const FVector2D& Row : Accel)
	{
		MaxAccel = FMath::Max(MaxAccel, Row.Y);
	}
	Out->SetNumberField(TEXT("gripG"), FMath::RoundToDouble(Grip / G * 1000.0) / 1000.0);
	Out->SetNumberField(TEXT("accelG"), FMath::RoundToDouble(MaxAccel / G * 1000.0) / 1000.0);
	Out->SetNumberField(TEXT("brakeG"), Brakes.Num() ? FMath::RoundToDouble(Brakes[Brakes.Num() / 2] / G * 1000.0) / 1000.0 : 0.0);
	Out->SetNumberField(TEXT("topSpeedKmh"), FMath::RoundToDouble(Top * 0.036 * 10.0) / 10.0);
	Out->SetBoolField(TEXT("topSpeedReached"), bTopReached);
	Out->SetArrayField(TEXT("accel"), Rows(Accel, 1.0 / G));
	Out->SetArrayField(TEXT("brake"), Rows(Brake, 1.0 / G));
	Out->SetArrayField(TEXT("coast"), Rows(Coast, 1.0 / G));
	Out->SetArrayField(TEXT("steer"), Rows(Steering, 100.0));  // 1/m of path curvature per unit of shaped steering input
	Out->SetStringField(TEXT("steerInput"), Shape.Name());
	double Front = 0.0, Rear = 0.0;
	int32 Fronts = 0, Rears = 0;
	for (int32 I = 0; I < WheelX.Num(); ++I)
	{
		(WheelSteers[I] ? Front : Rear) += WheelX[I];
		++(WheelSteers[I] ? Fronts : Rears);
	}
	if (Rears > 0)
	{
		Out->SetNumberField(TEXT("rearAxleCm"), FMath::RoundToDouble(Rear / Rears * 10.0) / 10.0);
	}
	if (Rears > 0 && Fronts > 0)
	{
		Out->SetNumberField(TEXT("wheelbaseCm"), FMath::RoundToDouble((Front / Fronts - Rear / Rears) * 10.0) / 10.0);
	}
	return Out;
}
} // namespace McpRacingMeasure
