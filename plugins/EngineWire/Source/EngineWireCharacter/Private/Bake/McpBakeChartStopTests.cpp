// Copyright (c) 2025 EngineWire Contributors

#include "Bake/McpBake.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/PlatformTime.h"
#include "Math/RandomStream.h"
#include "Misc/AutomationTest.h"
#include <atomic>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpBakeChartStopTest, "EngineWire.Character.BakeChartStop", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpBakeChartRectTest, "EngineWire.Character.BakeChartRect", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// One chart of 70000 triangles (a disc fanned from its centre, mapped flat, its hull every rim corner), so every phase
// of finding it checks the stop at least twice. A run to the end times the checks; then, for each phase, a stop raised
// at its second check, with the phase under way, ends the search at that check with no chart.
bool FMcpBakeChartStopTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	static constexpr int32 Rim = 70000;
	TArray<FVector3d> Pos;
	TArray<FVector2d> Uv;
	const auto Corner = [&Pos, &Uv](int32 K)
	{
		const double Angle = K < 0 ? 0.0 : 2.0 * UE_DOUBLE_PI * double(K % Rim) / Rim;
		const FVector3d P = K < 0 ? FVector3d::ZeroVector : FVector3d(FMath::Cos(Angle), FMath::Sin(Angle), 0.0) * 100.0;
		Pos.Add(P);
		Uv.Add(FVector2d(P.X / 200.0 + 0.5, P.Y / 200.0 + 0.5));
	};
	for (int32 K = 0; K < Rim; ++K)
	{
		Corner(-1);
		Corner(K);
		Corner(K + 1);
	}
	const TCHAR* const Phases[] = {TEXT("corners"), TEXT("edges"), TEXT("charts"), TEXT("points"), TEXT("sort"), TEXT("hull"), TEXT("sides")};
	TMap<FString, int32> Checks;
	TArray<McpBake::FChart> Whole;
	double Gap = 0.0, Limit = 0.0;
	for (int32 Try = 0; Try < 3 && (Try == 0 || Gap >= Limit); ++Try) // best of three: a busy machine takes the thread off its core
	{
		Checks.Reset();
		Gap = 0.0;
		double Last = FPlatformTime::Seconds();
		const double Began = Last;
		McpBake::AtChartCheck = [&Checks, &Last, &Gap](const TCHAR* Phase)
		{
			const double Now = FPlatformTime::Seconds();
			Gap = FMath::Max(Gap, Now - Last);
			Last = Now;
			++Checks.FindOrAdd(Phase);
		};
		Whole = McpBake::FindCharts(Pos, Uv);
		Gap = FMath::Max(Gap, FPlatformTime::Seconds() - Last);
		Limit = FMath::Max(0.1, (FPlatformTime::Seconds() - Began) / 2.0); // and is slower throughout
	}
	bool bEveryPhase = true;
	FString Counts;
	for (const TCHAR* Phase : Phases)
	{
		bEveryPhase &= Checks.FindRef(Phase) >= 2;
		Counts += FString::Printf(TEXT(" %s %d"), Phase, Checks.FindRef(Phase));
	}
	const FVector2d Size = Whole.Num() == 1 ? Whole[0].RectSize : FVector2d::ZeroVector;
	const FString Ran = FString::Printf(TEXT("run to the end: one chart in its square (%.4f x %.4f), checks%s, at most %.1f ms apart (limit %.0f)"), Size.X, Size.Y, *Counts, Gap * 1000.0, Limit * 1000.0);
	AddInfo(Ran);
	TestTrue(Ran, Whole.Num() == 1 && Size.Equals(FVector2d(1.0, 1.0), 1e-3) && bEveryPhase && Gap < Limit);
	for (const TCHAR* Phase : Phases)
	{
		std::atomic<bool> Stop{false};
		int32 Seen = 0, After = 0, Found = 0;
		double Raised = 0.0, Took = 0.0;
		McpBake::AtChartCheck = [&Stop, &Seen, &After, &Raised, Phase](const TCHAR* At)
		{
			if (Stop) ++After;
			else if (FCString::Strcmp(At, Phase) == 0 && ++Seen == 2)
			{
				Raised = FPlatformTime::Seconds();
				Stop = true;
			}
		};
		for (int32 Try = 0; Try < 3 && (Try == 0 || Took >= 0.1); ++Try)
		{
			Stop = false;
			Seen = 0;
			Found = McpBake::FindCharts(Pos, Uv, &Stop).Num();
			Took = FPlatformTime::Seconds() - Raised;
		}
		const FString Ended = FString::Printf(TEXT("a stop raised at the second %s check ends the search there (%d checks after it, %.2f ms) with no chart"), Phase, After, Took * 1000.0);
		AddInfo(Ended);
		TestTrue(Ended, Stop && After == 0 && Found == 0 && Took < 0.1);
	}
	McpBake::AtChartCheck = nullptr;
	return true;
}

// Rotating calipers against the rectangle along every pair of points (the smallest has a side along a hull edge, whose
// ends are two of the points), over clouds in a box, points on a line, a few points repeated and regular polygons, each
// at full size and at a dense chart's size in UV (1e-4 of it: hull sides down to 1e-5 long).
bool FMcpBakeChartRectTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FRandomStream Random(834);
	constexpr int32 Sets = 400;
	int32 Wrong = 0;
	double Worst = 0.0;
	// A direction from any two distinct points, however close.
	const auto Unit = [](const FVector2d& E) { const double Long = FMath::Max(FMath::Abs(E.X), FMath::Abs(E.Y)); return Long > 0.0 ? (E / Long).GetSafeNormal() : FVector2d::ZeroVector; };
	for (int32 Set = 0; Set < 2 * Sets; ++Set)
	{
		TArray<FVector2d> Points;
		const int32 N = 1 + (Set % Sets) % 41;
		const double Scale = Set < Sets ? 1.0 : 1e-4;
		const double Spin = Random.FRand() * UE_DOUBLE_PI;
		for (int32 I = 0; I < N; ++I)
		{
			const double T = Random.FRand();
			const double Around = Spin + 2.0 * UE_DOUBLE_PI * I / N;
			const FVector2d Box(Random.FRand() * 6.0 - 3.0, Random.FRand() * 2.0 - 1.0);
			const int32 Kind = Set % 4;
			if (Kind == 2 && I >= 4)
			{
				const FVector2d Again = Points[Random.RandHelper(4)];
				Points.Add(Again);
				continue;
			}
			Points.Add((Kind == 0 ? McpBake::Turn(Box, Spin) : Kind == 1 ? FVector2d(1.0 + 2.0 * T, -0.5 + 3.0 * T)
				: Kind == 2 ? Box : FVector2d(FMath::Cos(Around), FMath::Sin(Around)) * 2.0) * Scale);
		}
		FVector2d Min, Size;
		const double Angle = McpBake::MinAreaRect(Points, Min, Size);
		double Best = TNumericLimits<double>::Max();
		for (const FVector2d& A : Points)
			for (const FVector2d& B : Points)
			{
				const FVector2d U = Unit(B - A), V(-U.Y, U.X);
				if (U.IsZero()) continue;
				FVector2d Lo(TNumericLimits<double>::Max()), Hi(-TNumericLimits<double>::Max());
				for (const FVector2d& P : Points)
				{
					Lo = FVector2d(FMath::Min(Lo.X, P | U), FMath::Min(Lo.Y, P | V));
					Hi = FVector2d(FMath::Max(Hi.X, P | U), FMath::Max(Hi.Y, P | V));
				}
				Best = FMath::Min(Best, (Hi.X - Lo.X) * (Hi.Y - Lo.Y));
			}
		Best = Best == TNumericLimits<double>::Max() ? 0.0 : Best;
		bool bHolds = Size.X >= Size.Y;
		for (const FVector2d& P : Points)
		{
			const FVector2d R = McpBake::Turn(P, Angle) - Min;
			bHolds &= R.X >= -1e-9 * Scale && R.Y >= -1e-9 * Scale && R.X <= Size.X + 1e-9 * Scale && R.Y <= Size.Y + 1e-9 * Scale;
		}
		const double Gap = FMath::Abs(Size.X * Size.Y - Best) / (Scale * Scale);
		Worst = FMath::Max(Worst, Gap);
		Wrong += Gap <= 1e-8 * FMath::Max(1.0, Best / (Scale * Scale)) && bHolds ? 0 : 1;
	}
	// Of equal areas the squarer: a right triangle's 1 x 1 square, not the 1.41 x 0.71 rectangle along its long side.
	const TArray<FVector2d> Corners = {FVector2d(0, 0), FVector2d(1, 0), FVector2d(0, 1)};
	FVector2d Min, Size;
	McpBake::MinAreaRect(Corners, Min, Size);
	TestTrue(FString::Printf(TEXT("a right triangle stands on a leg (%.4f x %.4f)"), Size.X, Size.Y), Size.Equals(FVector2d(1.0, 1.0), 1e-9));
	const FString Text = FString::Printf(TEXT("the calipers' rectangle holds every point, lies flat and is the smallest in %d of %d point sets (worst area gap %g, at full size)"), 2 * Sets - Wrong, 2 * Sets, Worst);
	AddInfo(Text);
	TestTrue(Text, Wrong == 0);
	return true;
}
#endif
