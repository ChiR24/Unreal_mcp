// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

class FJsonObject;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

// Replay fidelity and killcams (manage_sequence verify_replay, fix_replay_coverage). A replay holds only what the
// network sends it: actors that do not replicate, or do not replicate their movement, stand still in it or are not
// there, and a killcam played from it shows nothing. The probe records the running Play session for a few seconds
// while it samples every moving actor, plays the recording back in the same session, samples the replay at the same
// times, and compares the two.
namespace McpReplay
{
struct FTrack
{
	FString Name;             // the actor's object name (stable for level actors)
	FString Label;
	FString Class;
	bool bReplicates = false;
	bool bReplicatesMovement = false;
	bool bSpawned = false;    // spawned during Play rather than placed in the level
	double NetUpdateHz = 0.0;
	double SlackSeconds = 0.0; // how late the replay may show a position: the recording's frame and the net update period
	TArray<FVector> Live;     // one per sample time
	TArray<FVector> Replay;   // the same times in the replay; empty when the actor is not in it
};

// The killcam check: the killer's view (its eyes, a 90 degree view) in the replay's last seconds, sampled with the
// same times; whether the victim was in frame and unblocked each time.
struct FKillcam
{
	FString Killer;
	FString Victim;
	double Seconds = 0.0;      // the window asked for
	double Recorded = 0.0;     // the replay's length
	bool bKillerFound = false;
	bool bVictimFound = false;
	TArray<bool> VictimSeen;   // one per sample in the window
};

struct FLimits
{
	double DivergeCm = 50.0;   // a replayed actor further than this from where it was is diverged
	double MovedCm = 10.0;     // an actor that travelled less than this live is not tracked
	double FrozenShare = 0.2;  // replay travel under this share of the live travel is frozen
	double SeenShare = 0.5;    // the killcam must show the victim at least this share of its window
};

// The verdict. Problems: missing_in_replay, frozen_in_replay, diverged, killcam_actor_missing, killcam_victim_unseen,
// killcam_window_short. Notes: resimulated (shown right though its movement is not recorded), choppy (the replay steps
// where the live path moved: a low net update rate), nothing_moved. One row per track.
TSharedPtr<FJsonObject> Measure(const TArray<FTrack>& Tracks, const FKillcam* Killcam, double Interval, const FLimits& Limits);

bool HandleVerifyReplay(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleFixReplayCoverage(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpReplay
