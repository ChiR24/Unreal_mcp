// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Containers/Ticker.h"
#include "Templates/SharedPointer.h"
#include "Replay/McpReplay.h"

class AActor;
class INetworkReplayStreamer;
class UGameInstance;
class UReplaySubsystem;
class UWorld;
struct FMcpCapabilityPrincipal;

// The verify_replay probe across frames: McpReplayProbe.cpp records the session and plays the recording back,
// McpReplaySample.cpp samples the replay and answers.
namespace McpReplay
{
UWorld* PlayWorld();
UReplaySubsystem* ReplayOf(UWorld* World);

// The actor of World that plays Track's part in the replay: a level actor by its name, one spawned in Play by its class,
// the nearest within 2 m of Where that is not Taken. Picked as Caller (null: the owner), whoever the code that asks runs as.
AActor* CounterpartOf(UWorld& World, const FTrack& Track, const FVector& Where, const TArray<TWeakObjectPtr<AActor>>& Taken, const FMcpCapabilityPrincipal* Caller);

class FProbe : public TSharedFromThis<FProbe>
{
public:
	TWeakObjectPtr<UEngineWireSubsystem> Bridge;
	FString RequestId;
	TSharedPtr<FMcpBridgeWebSocket> Socket;
	FString Name;
	double Interval = 0.1;
	int32 Samples = 31;
	FLimits Limits;
	TOptional<FKillcam> Killcam;
	TArray<FString> Only;  // the actors to track, by label or name; empty tracks every moving actor

	// Starts the recording and the ticker that carries the probe to its answer.
	void Start(UWorld& World);

private:
	enum class EStage : uint8 { Recording, Finalising, Loading, Replaying };
	EStage Stage = EStage::Recording;
	TWeakObjectPtr<UGameInstance> Game;     // the session judged for the caller at the start; it plays the replay too
	TSharedPtr<const FMcpCapabilityPrincipal> Caller;  // who asked: the ticker, which runs with no caller, picks actors as it
	TArray<FTrack> Tracks;
	TArray<TWeakObjectPtr<AActor>> Actors;  // per track: the live actor, then its replay counterpart
	TArray<int32> FirstReplay;              // per track: the first replay sample it was found in
	double StartTime = -1.0;
	double Deadline = 0.0;
	int32 Next = 0;
	int32 PastEnd = 0;  // sample times past the end of a replay that ran shorter than the recording: not compared
	FTSTicker::FDelegateHandle Handle;
	TSharedPtr<INetworkReplayStreamer> Streamer;  // lists the replays, to see the recording finished
	bool bListing = false;
	bool bFinalised = false;

	bool Tick(float DeltaSeconds);
	void Record(UWorld& World, UReplaySubsystem& Replay);
	void Finalise(UWorld& World, UReplaySubsystem& Replay);
	void Finish(bool bOk, const FString& Message, const TCHAR* Code, const TSharedPtr<FJsonObject>& Result = nullptr);
	// The REPLAY_TIMEOUT text: the stage that ran out of time, and what it had reached.
	FString Stalled(const UWorld& World) const;
	void SampleReplay(UWorld& World, int32 Sample, double Total);
	void Report(double Total);
};
} // namespace McpReplay
