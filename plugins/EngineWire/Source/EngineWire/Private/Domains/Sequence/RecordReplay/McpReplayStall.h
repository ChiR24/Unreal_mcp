// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Containers/Ticker.h"
#include "Engine/DemoNetDriver.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "UObject/UObjectGlobals.h"

// A replay shorter than the demo driver's playback buffer (5 s) is read whole on the first playback tick. When its
// first frame was recorded later than that tick's time, UDemoNetDriver::TickDemoPlayback waits at frame 0 for data it
// has already read, and the replay never plays. A seek past the first frame reads the stream again and plays it: the
// seek starts at 20 ms and doubles while the playback stays stalled.
struct FMcpReplayStall
{
	double StallTime = -1.0;  // the replay time the playback last stood at, since StallSince
	double StallSince = 0.0;
	double Seek = 0.0;        // the last seek made

	// Call on each tick while Driver plays at frame 0: seeks once the replay time has stood still for half a second.
	void Tick(UDemoNetDriver& Driver)
	{
		const double Now = FPlatformTime::Seconds();
		if (Driver.GetDemoCurrentTime() != StallTime)
		{
			StallTime = Driver.GetDemoCurrentTime();
			StallSince = Now;
			return;
		}
		if (Now - StallSince < 0.5 || Driver.IsFastForwarding() || Driver.GetDemoTotalTime() <= 0.f)
		{
			return;
		}
		Seek = Seek > 0.0 ? Seek * 2.0 : 0.02;
		Driver.GotoTimeInSeconds(static_cast<float>(FMath::Min(Seek, static_cast<double>(Driver.GetDemoTotalTime()))));
		StallSince = Now;
	}
};

// Watches a playback that Game just started until it plays past frame 0, stops, or 15 s pass, freeing it from that
// stall. The replay's level loads in place of the session's, so the driver is looked up on each tick.
inline void McpWatchReplayStart(UGameInstance* Game)
{
	const TWeakObjectPtr<UGameInstance> Weak = Game;
	const TSharedRef<FMcpReplayStall> Stall = MakeShared<FMcpReplayStall>();
	const double End = FPlatformTime::Seconds() + 15.0;
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Weak, Stall, End](float)
	{
		const UGameInstance* Live = Weak.Get();
		UWorld* World = Live ? Live->GetWorld() : nullptr;
		UDemoNetDriver* Driver = World ? World->GetDemoNetDriver() : nullptr;
		if (!Live || FPlatformTime::Seconds() > End || (Driver && Driver->GetDemoFrameNum() > 0))
		{
			return false;
		}
		if (Driver && Driver->IsPlaying())
		{
			Stall->Tick(*Driver);
		}
		return true;
	}));
}

// UE 5.0 only. At the start of a playback the replay's streaming source names may not have replicated yet; 5.0's
// AWorldPartitionReplay then leaves those sources unnamed (5.1 on names them "Source {i}"), and MassLOD adds every
// streaming source as a viewer and asserts it has a name (UMassLODSubsystem::SynchronizeViewers), which aborts the
// editor. A replay is recorded in the world it plays in, so the playing world tells: partitioned, with MassLOD loaded.
// Answers why the playback would abort, or empty when it is safe.
inline FString McpReplayPlaybackHazard(const UWorld& World)
{
#if !MCP_HAS_NAMED_REPLAY_STREAMING_SOURCES
	if (World.IsPartitionedWorld() && FindObject<UClass>(nullptr, TEXT("/Script/MassLOD.MassLODSubsystem")))
	{
		return TEXT("This engine (5.0) aborts when it plays back a replay of a World Partition level while MassLOD is loaded: "
			"the replay's streaming sources can arrive unnamed and MassLOD asserts on them (5.1 fixed it). Play it on 5.1 or "
			"later, or in a level without World Partition, or with the MassGameplay plugin off.");
	}
#endif
	return FString();
}
