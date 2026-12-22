// Copyright (c) 2025 EngineWire Contributors
//
// build_environment verify_lane_agents: the Mass agents on lanes in Play, watched for some seconds of game time. Every
// half second each agent with a lane location is sampled: where it is, the lane it follows, and the nearest lane point and
// that lane's width; then Judge (McpLaneAgentsJudge.cpp) says how many moved, how fast, on how many lanes, and what went wrong. The
// answer comes when the watch ends: the game keeps running meanwhile.

#include "Agents/McpLaneAgents.h"

#if MCP_HAS_ZONEGRAPH && MCP_HAS_MASS // the engine plugin this file reads is linked (EngineWireZoneGraph.Build.cs)

#include "Containers/Ticker.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "HAL/PlatformTime.h"
#include "Lanes/McpLanes.h"
#include "MassCommonFragments.h"
#include "MassEntityQuery.h"
#include "MassEntitySubsystem.h"
#include "MassExecutionContext.h"
#include "MassZoneGraphNavigationFragments.h"
#include "ZoneGraphSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

namespace McpLaneAgents
{
namespace
{
// The tickers of the watches started, so module shutdown can remove those still running.
TArray<FTSTicker::FDelegateHandle>& Watching()
{
	static TArray<FTSTicker::FDelegateHandle> Handles;
	return Handles;
}

struct FWatch
{
	TWeakObjectPtr<UEngineWireSubsystem> Bridge;
	FString RequestId;
	TSharedPtr<FMcpBridgeWebSocket> Socket;
	TWeakObjectPtr<UWorld> World;
	double Seconds = 10.0;
	double MaxRealSeconds = 160.0;
	double StartedWall = 0.0;
	double StartedGame = 0.0;
	int32 LanesTotal = 0;
	bool bCancelled = false;
	TArray<FSnapshot> Snapshots;
};

FSnapshot Sample(UWorld& World)
{
	FSnapshot Out;
	Out.Seconds = World.GetTimeSeconds();
	UMassEntitySubsystem* Entities = World.GetSubsystem<UMassEntitySubsystem>();
	const UZoneGraphSubsystem* Lanes = World.GetSubsystem<UZoneGraphSubsystem>();
	if (!Entities || !Lanes)
	{
		return Out;
	}
	FMassEntityManager& Manager = Entities->GetMutableEntityManager();
#if MCP_HAS_MASS_ENTITY_QUERY_BOUND_MANAGER
	FMassEntityQuery Query(Manager.AsShared());
#else
	FMassEntityQuery Query;
#endif
	Query.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadOnly);
	Query.AddRequirement<FMassZoneGraphLaneLocationFragment>(EMassFragmentAccess::ReadOnly);
	Query.AddRequirement<FAgentRadiusFragment>(EMassFragmentAccess::ReadOnly, EMassFragmentPresence::Optional);
	FMassExecutionContext Context(Manager);
	const auto Visit = [&](FMassExecutionContext& Chunk)
	{
		const TConstArrayView<FTransformFragment> Transforms = Chunk.GetFragmentView<FTransformFragment>();
		const TConstArrayView<FMassZoneGraphLaneLocationFragment> Locations = Chunk.GetFragmentView<FMassZoneGraphLaneLocationFragment>();
		const TConstArrayView<FAgentRadiusFragment> Radii = Chunk.GetFragmentView<FAgentRadiusFragment>();
		for (int32 Index = 0; Index < Chunk.GetNumEntities(); ++Index)
		{
			const FMassEntityHandle Entity = Chunk.GetEntity(Index);
			FSample& Each = Out.Agents.AddDefaulted_GetRef();
			Each.Id = (static_cast<uint64>(Entity.Index) << 32) | static_cast<uint32>(Entity.SerialNumber);
			Each.At = Transforms[Index].GetTransform().GetLocation();
			Each.RadiusCm = Radii.IsEmpty() ? 0.0 : Radii[Index].Radius;
			// The lane it follows (where it is in the lane graph), and the nearest lane point (whether it is on the lanes at
			// all: in an intersection the lane it follows lags the turn it is already making).
			const FZoneGraphLaneHandle& Lane = Locations[Index].LaneHandle;
			if (Lane.IsValid())
			{
				Each.bOnLane = true;
				Each.Lane = (static_cast<int64>(Lane.DataHandle.Index) << 32) | Lane.Index;
			}
			FZoneGraphLaneLocation Nearest;
			float DistanceSqr = 0.0f;
			const FZoneGraphStorage* Storage = nullptr;
			if (Lanes->FindNearestLane(FBox::BuildAABB(Each.At, FVector(2000.0)), FZoneGraphTagFilter(), Nearest, DistanceSqr)
				&& (Storage = Lanes->GetZoneGraphStorage(Nearest.LaneHandle.DataHandle)) != nullptr && Storage->Lanes.IsValidIndex(Nearest.LaneHandle.Index))
			{
				Each.LaneAt = Nearest.Position;
				Each.HalfWidthCm = Storage->Lanes[Nearest.LaneHandle.Index].Width * 0.5;
			}
			else
			{
				Each.LaneAt = Each.At + FVector(1.0e6, 0.0, 0.0);  // no lane within 20 m
			}
		}
	};
#if MCP_HAS_MASS_ENTITY_QUERY_BOUND_MANAGER
	Query.ForEachEntityChunk(Context, Visit);
#else
	Query.ForEachEntityChunk(Manager, Context, Visit);
#endif
	return Out;
}

void Finish(FWatch& Watch, bool bTimedOut)
{
	UEngineWireSubsystem* Bridge = Watch.Bridge.Get();
	if (!Bridge)
	{
		return;
	}
	Bridge->ClearAutomationRequestCancellation(Watch.RequestId);
	const TSharedPtr<FJsonObject> Result = Judge(Watch.Snapshots, Watch.LanesTotal, FJudgeOptions());
	// Evidence: the first three agents' positions over the watch.
	TArray<TSharedPtr<FJsonValue>> Paths;
	for (int32 Pick = 0; !Watch.Snapshots.IsEmpty() && Pick < FMath::Min(3, Watch.Snapshots[0].Agents.Num()); ++Pick)
	{
		const uint64 Id = Watch.Snapshots[0].Agents[Pick].Id;
		TArray<TSharedPtr<FJsonValue>> Path;
		for (int32 Index = 0; Index < Watch.Snapshots.Num(); Index += FMath::Max(1, Watch.Snapshots.Num() / 10))
		{
			if (const FSample* Seen = Watch.Snapshots[Index].Agents.FindByPredicate([Id](const FSample& Each) { return Each.Id == Id; }))
			{
				Path.Add(McpLanes::Point(Seen->At));
			}
		}
		Paths.Add(MakeShared<FJsonValueArray>(Path));
	}
	Result->SetArrayField(TEXT("paths"), Paths);
	Result->SetNumberField(TEXT("wallSeconds"), FMath::RoundToDouble(FPlatformTime::Seconds() - Watch.StartedWall));
	Result->SetBoolField(TEXT("timedOut"), bTimedOut);
	// Answered from the core ticker, after the dispatch ended: inside the request's brackets again (principal, change
	// watch, undo block, journal), which a reply sent straight from here would skip.
	const FString Message = FString::Printf(TEXT("%d agents watched %.0f s: %d moved, mean %.0f cm/s on %d of %d lanes; %s."),
		static_cast<int32>(Result->GetNumberField(TEXT("agents"))), Result->GetNumberField(TEXT("watchedSeconds")), static_cast<int32>(Result->GetNumberField(TEXT("moving"))),
		Result->GetNumberField(TEXT("meanSpeedCmS")), static_cast<int32>(Result->GetNumberField(TEXT("lanesDriven"))), Watch.LanesTotal,
		*Result->GetStringField(TEXT("verdict")));
	Bridge->RunLatentReply(Watch.RequestId, TEXT("build_environment verify_lane_agents"), [Bridge, Socket = Watch.Socket, RequestId = Watch.RequestId, Message, Result]()
	{
		Bridge->SendAutomationResponse(Socket, RequestId, true, Message, Result);
	});
}

// One editor frame: sample when half a second of game time passed; done when the watch is over, or nothing spawned
// within five seconds of it starting, or the game ran ten times slower than asked.
bool Tick(const TSharedRef<FWatch>& Watch)
{
	UWorld* World = Watch->World.Get();
	UEngineWireSubsystem* Bridge = Watch->Bridge.Get();
	if (!Bridge || Watch->bCancelled || !World || !GEditor || McpHandlerUtils::GetPlayWorld() != World)
	{
		if (Bridge)
		{
			Bridge->ClearAutomationRequestCancellation(Watch->RequestId);
			// From the core ticker, after the dispatch ended: inside the request's brackets again, as every answer here.
			Bridge->RunLatentReply(Watch->RequestId, TEXT("build_environment verify_lane_agents"), [Bridge, Watch]()
			{
				Bridge->SendAutomationError(Watch->Socket, Watch->RequestId, Watch->bCancelled ? TEXT("Cancelled.") : TEXT("Play stopped before the watch ended."), Watch->bCancelled ? TEXT("CANCELLED") : TEXT("NOT_PLAYING"));
			});
		}
		return false;
	}
	const double Now = World->GetTimeSeconds();
	if (Watch->Snapshots.IsEmpty() || Now - Watch->Snapshots.Last().Seconds >= 0.5)
	{
		FSnapshot Snapshot = Sample(*World);
		if (!Snapshot.Agents.IsEmpty() || !Watch->Snapshots.IsEmpty())
		{
			Watch->Snapshots.Add(MoveTemp(Snapshot));
		}
	}
	const bool bNone = Watch->Snapshots.IsEmpty() && Now - Watch->StartedGame >= 5.0;
	const bool bDone = !Watch->Snapshots.IsEmpty() && Watch->Snapshots.Last().Seconds - Watch->Snapshots[0].Seconds >= Watch->Seconds;
	const bool bSlow = FPlatformTime::Seconds() - Watch->StartedWall > Watch->MaxRealSeconds;
	if (bNone || bDone || bSlow)
	{
		Finish(*Watch, bSlow && !bDone && !bNone);
		return false;
	}
	return true;
}
} // namespace

bool HandleVerifyLaneAgents(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	UWorld* World = McpHandlerUtils::GetPlayWorld();
	if (!World)
	{
		Bridge.SendAutomationError(Socket, RequestId, TEXT("Start Play first: the agents spawn and move only in the game."), TEXT("NOT_PLAYING"));
		return true;
	}
	const TSharedRef<FWatch> Watch = MakeShared<FWatch>();
	Watch->Bridge = &Bridge;
	Watch->RequestId = RequestId;
	Watch->Socket = Socket;
	Watch->World = World;
	Watch->Seconds = FMath::Clamp(GetJsonNumberField(Payload, TEXT("seconds"), 10.0), 1.0, 600.0);
	// A slow renderer can take minutes of real time for seconds of game time; past this the watch ends with what it saw.
	Watch->MaxRealSeconds = FMath::Clamp(GetJsonNumberField(Payload, TEXT("maxRealSeconds"), Watch->Seconds * 10.0 + 60.0), 10.0, 3600.0);
	Watch->StartedWall = FPlatformTime::Seconds();
	Watch->StartedGame = World->GetTimeSeconds();
	McpLanes::FGraph Graph;
	TArray<AActor*> Stale;
	FString Error;
	McpLanes::Read(World, Graph, Stale, Error);
	Watch->LanesTotal = Graph.Lanes.Num();
	Bridge.RegisterAutomationRequestCancellation(RequestId, [Weak = TWeakPtr<FWatch>(Watch)]()
	{
		if (const TSharedPtr<FWatch> Pinned = Weak.Pin())
		{
			Pinned->bCancelled = true;
		}
	});
	Watching().Add(FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Watch](float) { return Tick(Watch); })));
	return true;
}

void StopWatches()
{
	for (const FTSTicker::FDelegateHandle& Handle : Watching())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(Handle); // one already finished is a no-op
	}
	Watching().Reset();
}
} // namespace McpLaneAgents

#endif // MCP_HAS_ZONEGRAPH && MCP_HAS_MASS
