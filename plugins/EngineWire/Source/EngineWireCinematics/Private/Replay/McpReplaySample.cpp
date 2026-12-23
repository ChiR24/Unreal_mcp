// Copyright (c) 2025 EngineWire Contributors
//
// manage_sequence verify_replay: the replay half of the probe. Each replay sample finds the tracked actors' replay
// counterparts (a level actor by name, an actor spawned in Play by class, nearest where the original was), reads where
// they are, and, in the killcam window, whether the killer's eyes see the victim; the last one answers.

#include "Replay/McpReplayProbe.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

#include "Camera/McpGameCamera.h"
#include "Dom/JsonObject.h"
#include "Engine/DemoNetDriver.h"
#include "EngineUtils.h"
#include "EngineWireSubsystem.h"
#include "Foundation/McpCapabilityPrincipal.h"

namespace McpReplay
{
FString FProbe::Stalled(const UWorld& World) const
{
	const double Wanted = Interval * (Samples - 1);
	if (Stage == EStage::Recording)
	{
		return StartTime < 0.0
			? FString(TEXT("The replay timed out recording: the recording never started."))
			: FString::Printf(TEXT("The replay timed out recording: game time reached %.2f s of the %.2f s to record (%d of %d samples)."),
				World.GetTimeSeconds() - StartTime, Wanted, Next, Samples);
	}
	if (Stage == EStage::Finalising)
	{
		return TEXT("The replay timed out waiting for the recording to be written (the replay streamer never listed it as finished).");
	}
	const UDemoNetDriver* Driver = World.GetDemoNetDriver();
	if (Stage == EStage::Loading)
	{
		return Driver ? FString::Printf(TEXT("The replay timed out starting playback: %s, at demo frame %d."),
			Driver->IsPlaying() ? TEXT("it plays") : TEXT("it does not play"), Driver->GetDemoFrameNum())
			: FString(TEXT("The replay timed out starting playback: no replay driver came up."));
	}
	return FString::Printf(TEXT("The replay timed out playing back: replay time reached %.2f s of %.2f s (%d of %d samples)."),
		Driver ? Driver->GetDemoCurrentTime() : 0.0, Driver ? Driver->GetDemoTotalTime() : 0.0, Next, Samples);
}

AActor* CounterpartOf(UWorld& World, const FTrack& Track, const FVector& Where, const TArray<TWeakObjectPtr<AActor>>& Taken, const FMcpCapabilityPrincipal* Caller)
{
	const McpCapabilityPrincipal::FActiveRequestScope AsCaller(Caller);
	AActor* Best = nullptr;
	double BestCm = 200.0;
	for (TActorIterator<AActor> It(&World); It; ++It)
	{
		if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(*It))
		{
			continue;
		}
		if (It->GetName() == Track.Name && !Track.bSpawned)
		{
			Best = *It;
			break;
		}
		const double Cm = FVector::Dist(It->GetActorLocation(), Where);
		if (Track.bSpawned && It->GetClass()->GetName() == Track.Class && Cm < BestCm && !Taken.Contains(*It))
		{
			Best = *It;
			BestCm = Cm;
		}
	}
	return Best;
}

void FProbe::SampleReplay(UWorld& World, int32 Sample, double Total)
{
	for (int32 Index = 0; Index < Tracks.Num(); ++Index)
	{
		FTrack& Track = Tracks[Index];
		Track.Replay.SetNum(Samples);
		if (!Actors[Index].IsValid())
		{
			Actors[Index] = CounterpartOf(World, Track, Track.Live[Sample], Actors, Caller.Get());
		}
		if (const AActor* Actor = Actors[Index].Get())
		{
			Track.Replay[Sample] = Actor->GetActorLocation();
			FirstReplay[Index] = FirstReplay[Index] == INDEX_NONE ? Sample : FirstReplay[Index];
		}
	}
	if (Killcam && Sample * Interval >= Total - Killcam->Seconds - 1e-3)
	{
		// By label or object name, as actorNames takes them (a label alone missed an actor named by its object name).
		const int32 KillerIndex = Tracks.IndexOfByPredicate([this](const FTrack& Track) { return Track.Label == Killcam->Killer || Track.Name == Killcam->Killer; });
		const int32 VictimIndex = Tracks.IndexOfByPredicate([this](const FTrack& Track) { return Track.Label == Killcam->Victim || Track.Name == Killcam->Victim; });
		AActor* Killer = KillerIndex == INDEX_NONE ? nullptr : Actors[KillerIndex].Get();
		AActor* Victim = VictimIndex == INDEX_NONE ? nullptr : Actors[VictimIndex].Get();
		Killcam->bKillerFound |= Killer != nullptr;
		Killcam->bVictimFound |= Victim != nullptr;
		bool bSeen = false;
		if (Killer && Victim)
		{
			McpGameCamera::FSample View;
			FRotator Eyes;
			Killer->GetActorEyesViewPoint(View.Camera, Eyes);
			View.Rotation = Eyes;
			const FVector Centre = Victim->GetComponentsBoundingBox(false, true).GetCenter();
			bool bInFront = false;
			const FVector2D Screen = McpGameCamera::Project(View, Centre, bInFront);
			FCollisionQueryParams Line(SCENE_QUERY_STAT(McpKillcamSight), true, Killer);
			Line.AddIgnoredActor(Victim);
			bSeen = bInFront && FMath::Abs(Screen.X) <= 1.0 && FMath::Abs(Screen.Y) <= 1.0 && !World.LineTraceTestByChannel(View.Camera, Centre, ECC_Visibility, Line);
		}
		Killcam->VictimSeen.Add(bSeen);
	}
}

void FProbe::Report(double Total)
{
	const int32 Compared = Samples - PastEnd;
	for (int32 Index = 0; Index < Tracks.Num(); ++Index)
	{
		FTrack& Track = Tracks[Index];
		Track.Live.SetNum(FMath::Min(Track.Live.Num(), Compared));
		Track.Replay.SetNum(FMath::Min(Track.Replay.Num(), Compared));
		if (FirstReplay[Index] == INDEX_NONE)
		{
			Track.Replay.Reset();
			continue;
		}
		// An actor the replay brings in a little late stands, until then, where it first appears.
		for (int32 Sample = 0; Sample < FirstReplay[Index]; ++Sample)
		{
			Track.Replay[Sample] = Track.Replay[FirstReplay[Index]];
		}
	}
	if (Killcam)
	{
		Killcam->Recorded = Total;
	}
	const TSharedPtr<FJsonObject> Result = Measure(Tracks, MCP_OPTIONAL_PTR(Killcam), Interval, Limits);
	Result->SetStringField(TEXT("replayName"), Name);
	Result->SetNumberField(TEXT("recordedSeconds"), FMath::RoundToDouble(Total * 100.0) / 100.0);
	Result->SetNumberField(TEXT("samplesPastReplayEnd"), PastEnd);
	Finish(true, FString::Printf(TEXT("Recorded %.1f s and replayed it: %d moving actors compared; %s."), Total, Tracks.Num(), *Result->GetStringField(TEXT("verdict"))),
		nullptr, Result);
}
} // namespace McpReplay
