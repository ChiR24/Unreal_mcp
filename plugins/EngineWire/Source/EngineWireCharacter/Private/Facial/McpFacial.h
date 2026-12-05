// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

class FJsonObject;
class UAnimSequence;
class USkeletalMesh;
class USoundWave;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

// Facial animation (animation_physics verify_facial_animation, clean_facial_animation, retarget_facial_animation,
// make_lipsync). A facial take is named weight curves (blend shapes, rig controls) sampled once a frame. The checks
// find what a capture leaves behind: one-frame spikes, frames where tracking was lost, weights out of range, jitter,
// and, given the line it was performed to, a mouth that runs ahead of or behind the voice. The edits clean those,
// move curves onto another rig's names, and make a mouth from a voice line; each answers with the checks run again.
namespace McpFacial
{
// One curve, a value a frame.
struct FTrack
{
	FString Name;
	TArray<float> Values;
};

// Curves on one frame grid.
struct FTake
{
	double FrameRate = 30.0;
	int32 Frames = 0;
	TArray<FTrack> Tracks;
};

// A voice line heard a frame at a time: loudness (RMS, 0-1 of its loudest frame) and zero crossings (0-1 of the most).
struct FVoice
{
	TArray<float> Loudness;
	TArray<float> Crossings;
};

struct FLimits
{
	float Min = 0.f;
	float Max = 1.f;
	float SpikeJump = 0.3f;    // a one-frame excursion of at least this, away and back, is a spike
	int32 DropoutFrames = 3;   // this many frames with every moving curve zero or held, ended by a jump, is a dropout
	double MaxLagMs = 80.0;    // how far the mouth may run from the voice
	double SearchMs = 500.0;   // the lag is looked for within this either way
	TArray<FString> MouthCurves;  // the curves that open the mouth; empty: found by name (jawOpen, mouthOpen)
};

// True when the curve moves at all (by more than 0.001).
bool Moves(const FTrack& Track);
// Frames (indexes) of one-frame spikes in Values.
TArray<int32> Spikes(const TArray<float>& Values, float Jump);
// Frame ranges [first, last] where tracking was lost.
TArray<TPair<int32, int32>> Dropouts(const FTake& Take, const FLimits& Limits);
// The tracks that open the mouth.
TArray<int32> MouthTracks(const FTake& Take, const TArray<FString>& Asked);
// How many frames Mouth runs behind Loudness (negative: ahead), within MaxFrames, and the correlation there.
int32 Lag(const TArray<float>& Mouth, const TArray<float>& Loudness, int32 MaxFrames, double& OutCorrelation);
// The checks. Targets: the names the rig the take plays on answers to (its morph targets), or null.
TSharedPtr<FJsonObject> Verify(const FTake& Take, const FVoice* Voice, const TSet<FString>* Targets, const FLimits& Limits);

struct FCleaning
{
	bool bClamp = true;
	bool bDespike = true;
	bool bFillDropouts = true;
	bool bSmooth = true;
	double MinCutoffHz = 3.0;  // One Euro filter: the cutoff at rest
	double Beta = 0.5;         // and how fast it opens with speed
	int32 ShiftFrames = 0;     // move every curve this many frames earlier (negative: later)
};
// Cleans Take in place; what changed, as counts.
TSharedPtr<FJsonObject> Clean(FTake& Take, const FCleaning& Cleaning, const FLimits& Limits);

struct FMapping
{
	FString From;
	FString To;
	float Scale = 1.f;
};
// A name reduced to its letters and digits, lower case: "CTRL_expressions_jawOpen" -> "ctrlexpressionsjawopen".
FString Normalized(const FString& Name);
// Source curve -> target name: the asked pairs, then each other source matched by name to exactly one target (equal,
// or one ending with the other once normalized). Sources with no match are left out.
TArray<FMapping> AutoMap(const TArray<FString>& Sources, const TArray<FString>& Targets, const TArray<FMapping>& Asked);
FTake Retarget(const FTake& Take, const TArray<FMapping>& Mapping);

// Interleaved 16-bit samples heard over Frames animation frames at FrameRate.
FVoice Listen(const TArray<int16>& Samples, int32 Channels, int32 SampleRate, double FrameRate, int32 Frames);

struct FLipSync
{
	FString Jaw = TEXT("jawOpen");
	FString Funnel = TEXT("mouthFunnel");  // empty: no funnel curve
	float Gain = 1.f;
	float Gate = 0.08f;       // loudness under this is silence
	double AttackMs = 25.0;   // how fast the jaw opens
	double ReleaseMs = 80.0;  // and closes
	double LeadMs = 0.0;      // the mouth moves this much before the sound
};
// A mouth for a voice: the jaw follows loudness above the gate, the lips round where the voice has few crossings.
FTake LipSync(const FVoice& Voice, double FrameRate, const FLipSync& Options);

// The engine side: a sequence's float curves read a key at a time; curves written a linear key a frame (marked as
// morph target curves where Rig has that morph target); a sound wave's imported samples heard over the take's frames.
bool ReadTake(const UAnimSequence& Sequence, FTake& Out);
void WriteTake(UAnimSequence& Sequence, const FTake& Take, const USkeletalMesh* Rig);
FString ReadVoice(const USoundWave& Sound, double FrameRate, int32 Frames, FVoice& Out);
// Frames a take at FrameRate needs to cover the sound (one key a frame, both ends kept).
int32 FramesFor(const USoundWave& Sound, double FrameRate);
TArray<FString> MorphNames(USkeletalMesh& Mesh);

bool HandleVerifyFacialAnimation(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleCleanFacialAnimation(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleRetargetFacialAnimation(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleMakeLipSync(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpFacial
