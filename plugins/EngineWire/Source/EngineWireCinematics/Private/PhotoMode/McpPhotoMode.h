// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

class FJsonObject;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

// Photo mode (manage_sequence verify_photo_mode). A photo mode freezes the game and frees a camera around the player.
// The probe pauses the running Play session the way the game does (the game mode's pause), watches what still moves
// or ticks the clock while paused, then sweeps a camera-sized sphere from the player's view out in many directions:
// how far a free camera can go before it touches the level, and whether it still sees the player from there.
namespace McpPhotoMode
{
// An actor that moved during the pause.
struct FMover
{
	FString Label;
	FString Class;
	FString Why;              // what keeps it going: ticks when paused, a component that does, or physics
	double MovedCm = 0.0;
	double TurnedDeg = 0.0;
};

// The free camera's reach from the view point: one sweep per direction.
struct FEnvelope
{
	TArray<FVector> Directions;
	TArray<double> FreeCm;    // per direction: how far the probe sphere went (MaxRadiusCm when nothing was hit)
	TArray<FString> HitBy;    // per direction: the actor the sweep hit, or empty
	TArray<bool> PawnSeen;    // per direction: the player is unblocked from the camera at the suggested radius
	double MaxRadiusCm = 500.0;
	double ProbeCm = 12.0;
	bool bStartBlocked = false;
};

struct FLimits
{
	double MovedCm = 1.0;      // a paused actor moving further than this (or turning TurnedDeg) leaks
	double TurnedDeg = 0.5;
	double MinRadiusCm = 150.0;// a suggested radius below this is cramped
	double Coverage = 0.75;    // the share of directions the suggested radius must keep free
	double SeenShare = 0.5;    // the player should be seen from at least this share of the envelope
};

// Directions spread evenly over the sphere (a Fibonacci lattice).
TArray<FVector> Directions(int32 Count);

// The largest radius that Coverage of the directions not aimed at the floor (more than 30 degrees down) reach
// unblocked, at most MaxRadiusCm.
double SuggestedRadius(const FEnvelope& Envelope, const FLimits& Limits);

// The verdict. Problems: moves_while_paused, clock_runs_while_paused, camera_starts_inside, cramped_envelope,
// player_hidden. Notes: hud_visible, player_not_checked, nothing_to_watch.
TSharedPtr<FJsonObject> Measure(const TArray<FMover>& Movers, int32 Watched, double WorldSeconds, double RealSeconds, const FEnvelope& Envelope,
	const TArray<FString>& Widgets, const FLimits& Limits);

bool HandleVerifyPhotoMode(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpPhotoMode
