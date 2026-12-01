// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

class APlayerController;
class FJsonObject;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;
class UWorld;

// Gameplay camera feel and combat framing (manage_character verify_gameplay_camera, tune_gameplay_camera). Whatever
// drives the camera (a spring arm, a Gameplay Cameras rig, a camera manager subclass), the player sees the player
// camera manager's view, so that is what is measured: the running Play world is stepped by hand at a fixed rate while
// the player's pawn walks and turns through a fixed probe, and every step the view, the pawn and the targets are
// sampled. The same probe from the same place gives the same samples, so a change to the camera shows as a change in
// the numbers.
namespace McpGameCamera
{
// Target visibility in one sample.
enum class ESeen : uint8 { OffScreen, Hidden, Seen };

struct FSample
{
	double Time = 0.0;
	FVector Camera = FVector::ZeroVector;
	FRotator Rotation = FRotator::ZeroRotator;
	float Fov = 90.f;      // horizontal, degrees
	float Aspect = 16.f / 9.f;
	FVector Pawn = FVector::ZeroVector;  // the pawn's bounds centre
	double PawnHeight = 0.0;             // its bounds height, cm
	bool bPawnHidden = false;            // every sight line to it is blocked
	bool bClipped = false;               // the camera's near plane is inside blocking geometry
	TArray<ESeen> Targets;
	TArray<FString> Blockers;            // per target, the actor in the way when it is hidden
};

struct FLimits
{
	double SafeFrame = 0.9;        // the player stays inside this share of the frame (from the centre)
	double JitterCm = 0.5;         // zig-zag amplitude that counts as jitter
	double JitterDeg = 0.25;
	double PopCm = 30.0;           // a one-step jump of the camera, beyond the pawn's own move
	double MaxTurnDegS = 720.0;
	double FovStepDeg = 2.0;
	double HiddenSeconds = 0.2;    // a hidden stretch at least this long is a problem; shorter ones are a note
	double PlayerScreenHeight = 0.3;  // the share of the frame height the player should fill
};

// The limits a request sets (playerScreenHeight, jitterCm, maxTurnDegS), the rest their defaults.
FLimits ReadLimits(const TSharedPtr<FJsonObject>& Payload);

// Where a point lands in a view: x and y from -1 to 1 across the frame, and whether it is in front.
FVector2D Project(const FSample& View, const FVector& Point, bool& bInFront);

// The verdict of a probe: problems (occluded, clipping, lost_player, pop, jitter, whip, fov_jump), notes
// (brief_occlusion, roll, pawn_still, player_small, player_large, target_out_of_frame), the numbers, and one row per target.
TSharedPtr<FJsonObject> Measure(const TArray<FSample>& Samples, const TArray<FString>& TargetNames, const FLimits& Limits);

// One number for how far a probe is from right, lower being better: what tune_gameplay_camera minimises.
double Score(const TSharedPtr<FJsonObject>& Measured);

// Walks and turns the player's pawn through the probe in the play world, stepping it at StepHz, sampling every step,
// then puts the pawn and its control rotation back. False (and OutError) without a player pawn.
bool Probe(UWorld& World, APlayerController& Player, const TArray<AActor*>& Targets, double StepHz, TArray<FSample>& OutSamples, FString& OutError);

bool HandleVerifyGameplayCamera(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleTuneGameplayCamera(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpGameCamera
