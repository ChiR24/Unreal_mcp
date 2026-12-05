// Copyright (c) 2025 EngineWire Contributors

#include "RacingLine/McpRacingLine.h"
#include "RacingLine/McpRacingTrack.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpRacingLineTest, "EngineWire.GameplayAI.RacingLine",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
// A counter-clockwise loop: a stadium of two straights of StraightCm joined by half circles of RadiusCm.
McpRacingLine::FTrack Stadium(double StraightCm, double RadiusCm, double HalfWidth, double Spacing)
{
	McpRacingLine::FTrack Track;
	const double Arc = PI * RadiusCm;
	const double Total = 2.0 * StraightCm + 2.0 * Arc;
	const int32 N = FMath::RoundToInt(Total / Spacing);
	for (int32 I = 0; I < N; ++I)
	{
		double S = Total * I / N;
		FVector2D P;
		if (S < StraightCm) { P = FVector2D(S, -RadiusCm); }
		else if ((S -= StraightCm) < Arc) { const double A = -HALF_PI + S / RadiusCm; P = FVector2D(StraightCm + RadiusCm * FMath::Cos(A), RadiusCm * FMath::Sin(A)); }
		else if ((S -= Arc) < StraightCm) { P = FVector2D(StraightCm - S, RadiusCm); }
		else { S -= StraightCm; const double A = HALF_PI + S / RadiusCm; P = FVector2D(RadiusCm * FMath::Cos(A), RadiusCm * FMath::Sin(A)); }
		Track.Centre.Add(P);
		Track.Left.Add(HalfWidth);
		Track.Right.Add(HalfWidth);
	}
	return Track;
}
} // namespace

bool FMcpRacingLineTest::RunTest(const FString& Parameters)
{
	using namespace McpRacingLine;
	FCar Car;
	{
		// A circle: the least curved line is the outer edge, and the car holds sqrt(grip x radius) all the way round.
		const FTrack Track = Stadium(0.0, 5000.0, 500.0, 100.0);
		FLine Line = Solve(Track);
		Profile(Line, Car);
		TestTrue(FString::Printf(TEXT("circle: the line runs the outer edge (offset %.1f)"), Line.Offset[10]), FMath::Abs(Line.Offset[10] + 500.0) < 1.0);
		const double Expected = FMath::Sqrt(Car.LateralGrip * 5500.0);
		TestTrue(FString::Printf(TEXT("circle: corner speed %.1f is sqrt(grip x 5500) = %.1f"), Line.Speed[5], Expected), FMath::Abs(Line.Speed[5] - Expected) < 0.01 * Expected);
		TestTrue(FString::Printf(TEXT("circle: lap %.2f s is 2 pi 5500 / v = %.2f s"), Line.LapSeconds, 2.0 * PI * 5500.0 / Expected),
			FMath::Abs(Line.LapSeconds - 2.0 * PI * 5500.0 / Expected) < 0.02 * Line.LapSeconds);
	}
	{
		// A stadium: the line goes wide, cuts the apex and goes wide again, so it is less curved and faster than the middle.
		const FTrack Track = Stadium(20000.0, 3000.0, 600.0, 100.0);
		TArray<double> Zero;
		Zero.Init(0.0, Track.Centre.Num());
		FLine Middle = Through(Track, Zero);
		Profile(Middle, Car);
		FLine Line = Solve(Track);
		Profile(Line, Car);
		TestTrue(TEXT("stadium: less bending energy than the centre line"), Line.Energy < 0.8 * Middle.Energy);
		TestTrue(FString::Printf(TEXT("stadium: faster lap (%.2f s against %.2f s)"), Line.LapSeconds, Middle.LapSeconds), Line.LapSeconds < Middle.LapSeconds);
		// Between parallel straights a half turn's radius cannot pass half the outer edges' spacing, so the least bent line
		// turns on the outer half; an independent optimiser (L-BFGS-B over the same discrete energy) reaches 0.0015949.
		const int32 Apex = FMath::RoundToInt((20000.0 + 0.5 * PI * 3000.0) / (2.0 * 20000.0 + 2.0 * PI * 3000.0) * Track.Centre.Num());
		TestTrue(FString::Printf(TEXT("stadium: the half turn is taken on the outer half (offset %.0f)"), Line.Offset[Apex]), Line.Offset[Apex] < -300.0);
		TestTrue(FString::Printf(TEXT("stadium: energy %.7f within 2%% of the reference optimum 0.0015949"), Line.Energy), Line.Energy < 1.02 * 0.0015949);
		bool bInside = true;
		for (int32 I = 0; I < Line.Offset.Num(); ++I)
		{
			bInside &= Line.Offset[I] <= Track.Left[I] + 1e-6 && Line.Offset[I] >= -Track.Right[I] - 1e-6;
		}
		TestTrue(TEXT("stadium: the line stays on the track"), bInside);
	}
	{
		// The car's measured edges: a run's rate at each speed, the road-load fit, and the pedal that holds a profile.
		TArray<FVector2D> Run;
		for (int32 I = 0; I <= 100; ++I)
		{
			Run.Emplace(I * 0.1, 100.0 + 400.0 * I * 0.1);  // 400 cm/s2 from 100 cm/s
		}
		const TArray<FVector2D> Rate = RateBySpeed(Run, 250.0, false);
		TestTrue(FString::Printf(TEXT("a steady 400 cm/s2 run reads 400 in every bin (%d bins, first %.1f)"), Rate.Num(), Rate.Num() ? Rate[0].Y : 0.0),
			Rate.Num() == 15 && FMath::Abs(Rate[0].Y - 400.0) < 0.5 && FMath::Abs(Rate.Last().Y - 400.0) < 0.5);
		TArray<FVector2D> Coast;
		for (double V = 1000.0; V <= 5000.0; V += 250.0)
		{
			Coast.Emplace(V, 50.0 + 4e-5 * V * V);
		}
		const FVector2D Load = FitRoadLoad(Coast);
		TestTrue(FString::Printf(TEXT("the road-load fit recovers c0 50 and c2 4e-5 (%.2f, %.2e)"), Load.X, Load.Y), FMath::Abs(Load.X - 50.0) < 0.01 && FMath::Abs(Load.Y - 4e-5) < 1e-9);
		FCar Measured;
		Measured.AccelBySpeed = {{0.0, 500.0}, {5000.0, 100.0}};
		Measured.BrakeBySpeed = {{0.0, 1000.0}, {5000.0, 1100.0}};
		Measured.CoastBySpeed = {{0.0, 50.0}, {5000.0, 150.0}};
		TestTrue(TEXT("holding a speed takes the throttle that covers the road load"), FMath::Abs(Measured.PedalFor(0.0, 2500.0) - 100.0 / (300.0 + 100.0)) < 1e-9);
		TestTrue(TEXT("slowing by less than the road load is a lighter throttle"), FMath::Abs(Measured.PedalFor(-50.0, 2500.0) - 50.0 / 400.0) < 1e-9);
		TestTrue(TEXT("slowing by more is the brake beyond it"), FMath::Abs(Measured.PedalFor(-550.0, 2500.0) + 450.0 / (1050.0 - 100.0)) < 1e-9);
		McpRacingSteer::FShape Squared;
		Squared.Function = 1;
		const TArray<double> Undo = McpRacingSteer::Inverse(Squared, 20);
		TestTrue(FString::Printf(TEXT("squared steering is undone by the square root (%.4f for a quarter)"), Undo[5]), Undo.Num() == 21 && FMath::Abs(Undo[5] - 0.5) < 1e-3 && FMath::Abs(Undo[20] - 1.0) < 1e-3);
	}
	{
		int32 A = 0, B = 0;
		const TArray<FVector2D> Eight = {{0, 0}, {100, 100}, {200, 0}, {100, -100}, {0, 100}, {-100, 0}};
		TestTrue(TEXT("a figure of eight crosses itself"), Crosses(Eight, A, B));
		const TArray<FVector2D> Square = {{0, 0}, {100, 0}, {100, 100}, {0, 100}};
		TestFalse(TEXT("a square does not"), Crosses(Square, A, B));
	}
	return true;
}
#endif
