// Copyright (c) 2025 EngineWire Contributors
#pragma once

// The engine side of the locomotion tracks: which bones touch the ground, a clip read frame by frame in component space,
// and the oracle over it.

#include "CoreMinimal.h"
#include "Locomotion/McpLocomotion.h"
#include "McpCharJson.h"

class FJsonObject;
class UAnimSequence;
class USkeletalMesh;
class UEngineWireSubsystem;
class FMcpBridgeWebSocket;

namespace McpLocomotion
{
/** A limb that stands on the ground: the bone the ankle (or a front paw's wrist) is, and the ball of its foot (its toe
 *  bone) when it has one. */
struct FLimb
{
	FString Name;       // leg_l, leg_r, front_l ...
	FName Ankle;
	FName Toe;          // NAME_None when the foot has no toe bone
	int32 Side = 0;
};

/** The body a clip moves: its limbs on the ground and the way it faces (component frame, horizontal unit). */
struct FBodyFrame
{
	TArray<FLimb> Limbs;
	FVector2D Forward = FVector2D(0.0, 1.0);
	FString From;       // anatomy, names or given
};

/** The limbs from the mesh's anatomy (its leg chains, and the front legs of a four-legged body), or the bones the payload
 *  names in feet (each with its first child as the toe), or every bone named foot. False (Why) when none is found. */
bool FindLimbs(const TSharedPtr<FJsonObject>& Payload, USkeletalMesh* Mesh, FBodyFrame& Out, FString& Why);

/** A clip read at a fixed rate: component-space paths of the contact points (ankle then toe of each limb) and the root. */
struct FClip
{
	UAnimSequence* Sequence = nullptr;
	double Dt = 1.0 / 120.0;
	double Length = 0.0;
	bool bLoop = true;
	bool bRootMotion = false;           // the root bone travels or turns: its motion is the clip's
	TArray<FName> Points;
	TArray<int32> PointLimb;
	TArray<TArray<FVector3d>> Paths;    // per point, per sample
	TArray<FVector3d> Root;
	double RootTurn = 0.0;              // rad over the clip, root yaw unwrapped
};
bool ReadClip(UAnimSequence* Sequence, const FBodyFrame& Body, double Rate, FClip& Out, FString& Why);

/** What the oracle is asked to check. */
struct FAuditOptions
{
	FTrigger Trigger;
	double SkateThreshold = 12.0;      // cm/s, planted
	double TurnRate = 0.0;             // rad/s an in-place clip is carried around
	bool bVelocity = false;            // Velocity given (in place), else fitted from the planted feet
	FVector2D Velocity = FVector2D::ZeroVector;
	FGround Ground;
	double MaxSkateRatio = 0.0;        // a clip passes with at most this share of planted samples skating
	bool bTrace = false;               // each point's samples in the answer: time, height, lift, speed, planted
};

/** The world motion of a clip, and its skate per contact point. */
struct FClipAudit
{
	FCarry Carry;
	FGround Ground;                    // the ground asked for, climbing the way the clip travels unless along was given
	bool bFitted = false;
	FClipMotion Motion;
	TArray<TArray<FVector3d>> World;   // per point
	TArray<TArray<bool>> Contact;
	TArray<FSkate> Skate;
	int32 SkateSamples = 0;
	int32 ContactSamples = 0;
	bool bPass = true;
	TSharedPtr<FJsonObject> Json;
};
FClipAudit AuditClip(const FClip& Clip, const FBodyFrame& Body, const FAuditOptions& Options);
FAuditOptions ReadAuditOptions(const TSharedPtr<FJsonObject>& Payload);
FGround ReadGround(const TSharedPtr<FJsonObject>& Payload);

/** The direction of V from Forward, degrees, positive to the right (the way the engine's yaw turns). */
double DirectionOf(const FVector2D& V, const FVector2D& Forward);

/** The time in a clip of Length that Time plays: held at the end, or with bWrap come round from the start (a time on a
 *  cycle's end reads the end). */
double ClipTime(double Time, double Length, bool bWrap);
/** Every key of Source at Dt, every bone of Ref, in component space (root motion left on the root); past its end a key
 *  holds the last pose, or with bWrap comes round from the start again (a looping clip played on). */
TArray<TArray<FTransform>> ReadKeys(UAnimSequence* Source, const FReferenceSkeleton& Ref, int32 NK, double Dt, bool bWrap = false);
/** The farthest a bone of Sequence, read at each key of Expected at Dt as ReadKeys reads it, lies from Expected (per key,
 *  per bone of Ref, component space), cm. */
double ReadBackError(UAnimSequence* Sequence, const FReferenceSkeleton& Ref, double Dt, const TArray<TArray<FTransform>>& Expected);
/** Every bone's track of Sequence rewritten from Output (per key, per bone of Ref, component space) at KeyRate, its
 *  length Output's keys, as one undoable edit named What. */
void WriteTracks(UAnimSequence* Sequence, const FReferenceSkeleton& Ref, int32 KeyRate, const TArray<TArray<FTransform>>& Output, const TCHAR* What);
/** The same from local keys (per key, per bone of Ref, relative to the parent), written as they are: a pose with
 *  non-uniform scale is kept exactly, which a component-space round trip through GetRelativeTransform is not. */
void WriteLocalTracks(UAnimSequence* Sequence, const FReferenceSkeleton& Ref, int32 KeyRate, const TArray<TArray<FTransform>>& Local, const TCHAR* What);
/** Whether Sequence, read back, holds KeyRate fps over NK keys as written; false with the refusal when the engine kept
 *  another rate or length. */
bool CheckWritten(const UAnimSequence* Sequence, int32 KeyRate, int32 NK, FString& OutError);
/** A copy of Source for a bake to write into, in the transient package: it is moved to the bake's output once it is
 *  known good (McpMoveStagedToOutput), and a bake refused before then leaves the previous output as it was. */
UAnimSequence* StageSequence(UAnimSequence* Source);

/** The most keys one bake takes (seconds times rate): each is a full pose per copy of the clip, simulated or solved on
 *  the editor's thread, so a long take is refused rather than held in memory and frozen through. A minute at 60 Hz. */
constexpr int32 MaxBakeKeys = 3600;
/** Whether Seconds at Rate is within MaxBakeKeys; false with the refusal (TOO_MANY_KEYS) naming the cap. */
bool BakeCapped(double Seconds, double Rate, FString& OutError);

bool HandleAuditLocomotion(UEngineWireSubsystem& Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleCompileFootLock(UEngineWireSubsystem& Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpLocomotion
