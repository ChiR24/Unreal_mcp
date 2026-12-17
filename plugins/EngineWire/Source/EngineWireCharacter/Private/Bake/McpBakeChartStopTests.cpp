// Copyright (c) 2025 EngineWire Contributors

#include "Bake/McpBake.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include <atomic>
#include <thread>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpBakeChartStopTest, "EngineWire.Character.BakeChartStop", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// One chart of 60000 triangles (a disc fanned from its centre, mapped flat): its hull holds every rim corner, so its
// smallest rectangle alone takes many seconds. A stop raised while the chart is measured ends the search within a
// moment, with no chart.
bool FMcpBakeChartStopTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	constexpr int32 Rim = 60000;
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
	std::atomic<bool> Stop{false};
	std::atomic<double> Ended{0.0};
	int32 Found = -1;
	std::thread Find([&] { Found = McpBake::FindCharts(Pos, Uv, &Stop).Num(); Ended = FPlatformTime::Seconds(); });
	FPlatformProcess::Sleep(1.5f);
	const bool bRunning = Ended.load() == 0.0;
	const double Raised = FPlatformTime::Seconds();
	Stop = true;
	Find.join();
	TestTrue(FString::Printf(TEXT("a stop raised while the chart is measured ends it (%.1f ms after) with no chart"), (Ended.load() - Raised) * 1000.0),
		bRunning && Found == 0 && Ended.load() - Raised < 0.1);
	return true;
}
#endif
