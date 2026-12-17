// Copyright (c) 2025 EngineWire Contributors
//
// build_environment simulate_traffic: cars driven on the level's built lanes (Simulate in McpLanesTraffic.cpp),
// changing nothing. Problems: gridlock (every car stood still for 30 s: where they stand), jam (lanes where a car stood a
// minute while others moved), stranded (cars that reached a lane leading nowhere) and stale (the lanes are older than
// their shapes, so the run is of the last build).

#include "Lanes/McpLanes.h"

#if MCP_HAS_ZONEGRAPH // the engine plugin this file reads is linked (EngineWireZoneGraph.Build.cs)

#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Async/Async.h"
#include "HAL/PlatformTime.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

namespace McpLanes
{
namespace
{
void AnswerTraffic(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FMcpBridgeWebSocket>& Socket, const FGraph& Graph, const FTraffic& Run,
	const TArray<TSharedPtr<FJsonValue>>& StaleRows, double Started)
{
	const auto Points = [&](const TArray<int32>& Lanes)
	{
		TArray<TSharedPtr<FJsonValue>> Rows;
		for (const int32 Lane : Lanes)
		{
			Rows.Add(Point(Graph.Lanes[Lane].Middle()));
		}
		return Rows;
	};
	TArray<TSharedPtr<FJsonValue>> Problems, Stranded;
	for (const FVector& At : Run.Stranded)
	{
		if (Stranded.Num() < 50)
		{
			Stranded.Add(Point(At));
		}
	}
	AddProblem(Problems, TEXT("stale"), TEXT("Zone shapes changed since the lanes were built; this ran on the last build."), StaleRows);
	AddProblem(Problems, TEXT("gridlock"), FString::Printf(TEXT("Every car stood still for 30 s by %.0f s: the lanes where they stand."), Run.GridlockAt), Points(Run.GridlockLanes));
	AddProblem(Problems, TEXT("jam"), TEXT("Lanes where a car stood a minute or more while others moved."), Points(Run.JamLanes));
	AddProblem(Problems, TEXT("stranded"), TEXT("Cars that reached a lane leading nowhere (they leave the run)."), Stranded, Run.Stranded.Num());
	int32 Driven = 0;
	for (const int32 Trips : Run.LaneTrips)
	{
		Driven += Trips > 0;
	}
	const TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetStringField(TEXT("verdict"), Problems.IsEmpty() ? TEXT("ok") : TEXT("problems"));
	Result->SetArrayField(TEXT("problems"), Problems);
	Result->SetNumberField(TEXT("cars"), Run.Placed);
	Result->SetNumberField(TEXT("simulatedSeconds"), FMath::RoundToDouble(Run.SimSeconds * 10.0) / 10.0);
	Result->SetNumberField(TEXT("meanSpeedCmS"), FMath::RoundToDouble(Run.MeanSpeedCmS));
	Result->SetNumberField(TEXT("lanesDriven"), Driven);
	Result->SetNumberField(TEXT("lanes"), Graph.Lanes.Num());
	Result->SetNumberField(TEXT("lanesPerMinute"), FMath::RoundToDouble(Run.Trips / FMath::Max(Run.SimSeconds / 60.0, 1e-6) * 10.0) / 10.0);
	if (Run.GridlockAt >= 0.0)
	{
		Result->SetNumberField(TEXT("gridlockAtSeconds"), FMath::RoundToDouble(Run.GridlockAt * 10.0) / 10.0);
	}
	Result->SetNumberField(TEXT("ms"), FMath::RoundToDouble((FPlatformTime::Seconds() - Started) * 1000.0));
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("%d cars for %.0f s on %d lanes: mean %.0f cm/s, %d lanes driven; %s."), Run.Placed, Run.SimSeconds, Graph.Lanes.Num(),
		Run.MeanSpeedCmS, Driven, Problems.IsEmpty() ? TEXT("no problems") : *FString::Printf(TEXT("%d kinds of problem"), Problems.Num())), Result);
}
} // namespace

bool HandleSimulateTraffic(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	UWorld* World = GEditor ? (McpHandlerUtils::IsPlaySessionRunning() ? McpHandlerUtils::GetPlayWorld() : McpHandlerUtils::GetEditorWorld()) : nullptr;
	FGraph Graph;
	TArray<AActor*> Stale;
	FString Error;
	if (!Read(World, Graph, Stale, Error) || Graph.Lanes.IsEmpty())
	{
		Bridge.SendAutomationError(Socket, RequestId, Error.IsEmpty() ? TEXT("The lanes were never built: build ZoneGraph first.") : Error, TEXT("NO_LANE_GRAPH"));
		return true;
	}
	FTrafficOptions O;
	O.Vehicles = FMath::Clamp(static_cast<int32>(GetJsonNumberField(Payload, TEXT("vehicles"), O.Vehicles)), 1, 5000);
	O.Seconds = FMath::Clamp(GetJsonNumberField(Payload, TEXT("seconds"), O.Seconds), 1.0, 7200.0);
	O.SpeedCmS = FMath::Clamp(GetJsonNumberField(Payload, TEXT("speedCmS"), O.SpeedCmS), 10.0, 20000.0);
	O.LengthCm = FMath::Clamp(GetJsonNumberField(Payload, TEXT("carLengthCm"), O.LengthCm), 10.0, 5000.0);
	O.Seed = static_cast<int32>(GetJsonNumberField(Payload, TEXT("seed"), 1.0));
	const double Started = FPlatformTime::Seconds();
	TArray<TSharedPtr<FJsonValue>> StaleRows;
	for (AActor* Each : Stale)
	{
		StaleRows.Add(MakeShared<FJsonValueString>(Each->GetActorNameOrLabel()));
	}
	// Up to 5,000 cars for two hours of game time: the run is plain data, so it goes to a worker and the editor keeps
	// running; the reply comes back on the game thread.
	const TSharedRef<FGraph> Shared = MakeShared<FGraph>(MoveTemp(Graph));
	const TWeakObjectPtr<UEngineWireSubsystem> Owner(&Bridge);
	Async(EAsyncExecution::ThreadPool, [Shared, O, Owner, RequestId, Socket, StaleRows, Started]()
	{
		const TSharedRef<FTraffic> Run = MakeShared<FTraffic>(Simulate(*Shared, Conflicts(*Shared), O));
		AsyncTask(ENamedThreads::GameThread, [Shared, Run, Owner, RequestId, Socket, StaleRows, Started]()
		{
			if (UEngineWireSubsystem* Self = Owner.Get())
			{
				Self->RunLatentReply(RequestId, TEXT("build_environment simulate_traffic"), [Self, RequestId, Socket, Shared, Run, StaleRows, Started]() { AnswerTraffic(*Self, RequestId, Socket, *Shared, *Run, StaleRows, Started); });
			}
		});
	});
	return true;
}
} // namespace McpLanes

#endif // MCP_HAS_ZONEGRAPH
