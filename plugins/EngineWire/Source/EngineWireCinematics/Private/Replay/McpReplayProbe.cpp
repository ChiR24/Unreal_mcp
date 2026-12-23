// Copyright (c) 2025 EngineWire Contributors
//
// manage_sequence verify_replay: the probe's record half. It runs across frames: the running Play session is recorded
// while every movable actor is sampled at a fixed interval of world time, then the recording is played back in the
// same session (McpReplaySample.cpp samples it). The session is left playing the replay.

#include "Replay/McpReplayProbe.h"

#include "Camera/PlayerCameraManager.h"
#include "Containers/Ticker.h"
#include "Domains/Sequence/RecordReplay/McpReplayStall.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Engine/Brush.h"
#include "Engine/DemoNetDriver.h"
#include "Engine/GameInstance.h"
#include "EngineUtils.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "GameFramework/Controller.h"
#include "GameFramework/HUD.h"
#include "GameFramework/Info.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "NetworkReplayStreaming.h"
#include "ReplaySubsystem.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

namespace McpReplay
{
UWorld* PlayWorld() { return McpHandlerUtils::GetPlayWorld(); }

UReplaySubsystem* ReplayOf(UWorld* World)
{
	UGameInstance* Game = World ? World->GetGameInstance() : nullptr;
	return Game ? Game->GetSubsystem<UReplaySubsystem>() : nullptr;
}

namespace
{
bool Trackable(const AActor& Actor)
{
	const USceneComponent* Root = Actor.GetRootComponent();
	return Root && Root->Mobility == EComponentMobility::Movable && !Actor.IsA<AInfo>() && !Actor.IsA<AController>() && !Actor.IsA<APlayerCameraManager>()
		&& !Actor.IsA<AHUD>() && !Actor.IsA<ABrush>();
}
} // namespace

void FProbe::Start(UWorld& World)
{
	const FMcpCapabilityPrincipal* const Asking = McpCapabilityPrincipal::ActiveRequestPrincipal();
	Caller = Asking ? MakeShared<FMcpCapabilityPrincipal>(*Asking).ToSharedPtr() : nullptr;
	// A replay frame is recorded demo.RecordHz times a second, and an actor's position at most at its net update rate.
	const IConsoleVariable* RecordHz = IConsoleManager::Get().FindConsoleVariable(TEXT("demo.RecordHz"));
	const double FramePeriod = 1.0 / FMath::Max(RecordHz ? RecordHz->GetFloat() : 8.0, 1.0);
	for (TActorIterator<AActor> It(&World); It && Actors.Num() < 512; ++It)
	{
		const bool bNamed = Only.IsEmpty() || Only.Contains(It->GetActorLabel()) || Only.Contains(It->GetName())
			|| (Killcam && (It->GetActorLabel() == Killcam->Killer || It->GetActorLabel() == Killcam->Victim));
		// A restricted caller tracks only the actors within its paths.
		if (bNamed && Trackable(**It) && McpCapabilityPrincipal::ActiveRequestPermitsObject(*It))
		{
			FTrack& Track = Tracks.AddDefaulted_GetRef();
			Track.Name = It->GetName();
			Track.Label = It->GetActorLabel();
			Track.Class = It->GetClass()->GetName();
			Track.bReplicates = It->GetIsReplicated();
			Track.bReplicatesMovement = It->IsReplicatingMovement();
			Track.bSpawned = !It->IsNetStartupActor();
#if MCP_HAS_ACTOR_NET_UPDATE_FREQUENCY_ACCESSORS
			Track.NetUpdateHz = It->GetNetUpdateFrequency();
#else
			Track.NetUpdateHz = It->NetUpdateFrequency;
#endif
			Track.SlackSeconds = FramePeriod + 1.0 / FMath::Max(Track.NetUpdateHz, 1.0);
			Actors.Add(*It);
		}
	}
	const TArray<FString> Unknown = Only.FilterByPredicate([this](const FString& Wanted)
		{ return !Tracks.ContainsByPredicate([&Wanted](const FTrack& Track) { return Track.Label == Wanted || Track.Name == Wanted; }); });
	if (!Unknown.IsEmpty())
	{
		Finish(false, FString::Printf(TEXT("No movable actor named %s in Play."), *FString::Join(Unknown, TEXT(", "))), TEXT("NOT_FOUND"));
		return;
	}
	Game = World.GetGameInstance();
	ReplayOf(&World)->RecordReplay(Name, Name, {}, nullptr);
	Deadline = FPlatformTime::Seconds() + Interval * Samples * 2.0 + 15.0;
	// The ticker holds the probe until it answers (Finish removes it).
	Handle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Self = AsShared()](float DeltaSeconds) { return Self->Tick(DeltaSeconds); }));
}

void FProbe::Finish(bool bOk, const FString& Message, const TCHAR* Code, const TSharedPtr<FJsonObject>& Result)
{
	FTSTicker::GetCoreTicker().RemoveTicker(Handle);
	if (UEngineWireSubsystem* Live = Bridge.Get())
	{
		// Mostly answered from the core ticker, after the dispatch ended: inside the request's brackets again (principal,
		// change watch, undo block, journal), which a reply sent straight from here would skip. From Start, still inside
		// the dispatch, it runs at once.
		Live->RunLatentReply(RequestId, TEXT("manage_sequence verify_replay"),
			[Live, Socket = Socket, RequestId = RequestId, bOk, Message, Result, ErrorCode = FString(Code ? Code : TEXT(""))]()
			{
				if (bOk) { Live->SendAutomationResponse(Socket, RequestId, true, Message, Result); }
				else { Live->SendAutomationError(Socket, RequestId, Message, ErrorCode); }
			});
	}
}

bool FProbe::Tick(float)
{
	const TSharedRef<FProbe> Keep = AsShared();
	// The ticker runs with no caller, so PlayWorld() judges nothing here: only a world of the session the probe started
	// in is read (the replay loads one of its own), and one of any other session ends the probe as Play stopped.
	UWorld* const Seen = PlayWorld();
	UWorld* World = Seen && Seen->GetGameInstance() == Game.Get() ? Seen : nullptr;
	UReplaySubsystem* Replay = ReplayOf(World);
	const bool bLate = FPlatformTime::Seconds() > Deadline;
	if (Seen == World && (!World || !Replay) && Stage == EStage::Loading && !bLate)
	{
		return true;  // the replay's level is loading in place of the session's
	}
	if (!World || !Replay || bLate)
	{
		Finish(false, World ? Stalled(*World) : FString(TEXT("Play stopped during the probe.")), World ? TEXT("REPLAY_TIMEOUT") : TEXT("PIE_NOT_RUNNING"));
		return false;
	}
	if (Stage == EStage::Recording)
	{
		Record(*World, *Replay);
	}
	else if (Stage == EStage::Finalising)
	{
		Finalise(*World, *Replay);
	}
	else if (Stage == EStage::Loading)
	{
		const UDemoNetDriver* Driver = World->GetDemoNetDriver();
		if (Driver && Driver->IsPlaying() && Driver->GetDemoFrameNum() > 0)
		{
			Stage = EStage::Replaying;
			Next = 0;
			Actors.Init(nullptr, Tracks.Num());
			FirstReplay.Init(INDEX_NONE, Tracks.Num());
		}
	}
	else
	{
		const UDemoNetDriver* Driver = World->GetDemoNetDriver();
		const double Time = Driver ? Driver->GetDemoCurrentTime() : 0.0;
		const double Total = Driver ? Driver->GetDemoTotalTime() : 0.0;
		const McpCapabilityPrincipal::FActiveRequestScope AsCaller(Caller.Get());
		while (Next < Samples && Time >= Next * Interval)
		{
			SampleReplay(*World, Next++, Total);
		}
		// A replay that ends before the recording's last sample time holds nothing for the rest: those are left out of
		// the comparison and counted, not all taken at once from its last frame.
		if (Next < Samples && Time >= Total - 0.01)
		{
			PastEnd = Samples - Next;
			Next = Samples;
		}
		if (Next >= Samples)
		{
			Report(Total);
			return false;
		}
	}
	return true;
}

void FProbe::Record(UWorld& World, UReplaySubsystem& Replay)
{
	if (StartTime < 0.0)
	{
		StartTime = Replay.IsRecording() ? World.GetTimeSeconds() : -1.0;
		return;
	}
	const double Time = World.GetTimeSeconds() - StartTime;
	while (Next < Samples && Time >= Next * Interval)
	{
		for (int32 Index = 0; Index < Tracks.Num(); ++Index)
		{
			const AActor* Actor = Actors[Index].Get();
			Tracks[Index].Live.Add(Actor ? Actor->GetActorLocation() : (Tracks[Index].Live.IsEmpty() ? FVector::ZeroVector : Tracks[Index].Live.Last()));
		}
		++Next;
	}
	if (Next < Samples)
	{
		return;
	}
	Replay.StopReplay();
	// Only what moved is worth comparing, and the killcam's two actors.
	for (int32 Index = Tracks.Num() - 1; Index >= 0; --Index)
	{
		double Travel = 0.0;
		for (int32 Step = 1; Step < Tracks[Index].Live.Num(); ++Step)
		{
			Travel += FVector::Dist(Tracks[Index].Live[Step - 1], Tracks[Index].Live[Step]);
		}
		const bool bKillcam = Killcam && (Tracks[Index].Label == Killcam->Killer || Tracks[Index].Label == Killcam->Victim);
		if (Travel < Limits.MovedCm && !bKillcam)
		{
			Tracks.RemoveAt(Index);
			Actors.RemoveAt(Index);
		}
	}
	Stage = EStage::Finalising;
	Streamer = FNetworkReplayStreaming::Get().GetFactory().CreateReplayStreamer();
}

// The streamer finishes writing a stopped recording on its own thread: the replay is played once the streamer lists
// it as finished (no longer live). Playing it earlier finds no valid header.
void FProbe::Finalise(UWorld& World, UReplaySubsystem& Replay)
{
	if (bFinalised)
	{
		Stage = EStage::Loading;
		Streamer.Reset();
		if (const FString Hazard = McpReplayPlaybackHazard(World); !Hazard.IsEmpty())
		{
			Finish(false, Hazard, TEXT("PLAYBACK_UNSAFE_ON_ENGINE"));
			return;
		}
		if (!Replay.PlayReplay(Name, &World, {}))
		{
			Finish(false, TEXT("The recording did not play back."), TEXT("PLAYBACK_FAILED"));
			return;
		}
		McpWatchReplayStart(World.GetGameInstance());
		return;
	}
	if (bListing || !Streamer)
	{
		return;
	}
	bListing = true;
	const TWeakPtr<FProbe> Weak = AsShared();
	Streamer->EnumerateStreams(FNetworkReplayVersion(), INDEX_NONE, FString(), {}, FEnumerateStreamsCallback::CreateLambda([Weak](const FEnumerateStreamsResult& Result)
	{
		if (const TSharedPtr<FProbe> Self = Weak.Pin())
		{
			Self->bListing = false;
			Self->bFinalised = Result.FoundStreams.ContainsByPredicate([&Self](const FNetworkReplayStreamInfo& Info) { return Info.Name == Self->Name && !Info.bIsLive; });
			// Earlier probes' recordings are removed: only this run's is kept (the reply names it), so probes do not pile
			// up in the project's demos. A streamer of its own carries the deletes, which outlive this probe's.
			static TSharedPtr<INetworkReplayStreamer> Cleanup;
			for (const FNetworkReplayStreamInfo& Info : Result.FoundStreams)
			{
				if (Self->bFinalised && Info.Name != Self->Name && Info.Name.StartsWith(TEXT("McpReplayProbe_")) && !Info.bIsLive)
				{
					Cleanup = Cleanup.IsValid() ? Cleanup : FNetworkReplayStreaming::Get().GetFactory().CreateReplayStreamer();
					Cleanup->DeleteFinishedStream(Info.Name, FDeleteFinishedStreamCallback());
				}
			}
		}
	}));
}

bool HandleVerifyReplay(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	UWorld* World = PlayWorld();
	UReplaySubsystem* Replay = ReplayOf(World);
	if (!World || !Replay)
	{
		Bridge.SendAutomationError(Socket, RequestId, TEXT("A replay is recorded from a running Play session: start one (control_editor play) first."), TEXT("PIE_NOT_RUNNING"));
		return true;
	}
	if (Replay->IsRecording() || Replay->IsPlaying())
	{
		Bridge.SendAutomationError(Socket, RequestId, TEXT("A replay is already recording or playing in this session: restart Play for a clean probe."), TEXT("REPLAY_BUSY"));
		return true;
	}
	const TSharedRef<FProbe> Probe = MakeShared<FProbe>();
	Probe->Bridge = &Bridge;
	Probe->RequestId = RequestId;
	Probe->Socket = Socket;
	Probe->Name = FString::Printf(TEXT("McpReplayProbe_%lld"), FDateTime::UtcNow().ToUnixTimestamp());
	const double Seconds = FMath::Clamp(GetJsonNumberField(Payload, TEXT("seconds"), 3.0), 1.0, 8.0);
	Probe->Interval = FMath::Clamp(GetJsonNumberField(Payload, TEXT("intervalSeconds"), 0.1), 0.05, 0.5);
	Probe->Samples = FMath::RoundToInt(Seconds / Probe->Interval) + 1;
	Probe->Limits.DivergeCm = FMath::Max(GetJsonNumberField(Payload, TEXT("toleranceCm"), Probe->Limits.DivergeCm), 1.0);
	Probe->Only = McpGetStringListField(Payload, TEXT("actorNames"), TEXT("actorName"));
	const FString Killer = GetJsonStringField(Payload, TEXT("killer"));
	const FString Victim = GetJsonStringField(Payload, TEXT("victim"));
	if (Killer.IsEmpty() != Victim.IsEmpty())
	{
		Bridge.SendAutomationError(Socket, RequestId, TEXT("A killcam check names both the killer and the victim."), TEXT("INVALID_ARGUMENT"));
		return true;
	}
	if (!Killer.IsEmpty())
	{
		FKillcam Killcam;
		Killcam.Killer = Killer;
		Killcam.Victim = Victim;
		Killcam.Seconds = FMath::Clamp(GetJsonNumberField(Payload, TEXT("killcamSeconds"), Seconds), 0.5, 600.0);
		Probe->Killcam = Killcam;
	}
	Probe->Start(*World);
	return true;
}
} // namespace McpReplay
