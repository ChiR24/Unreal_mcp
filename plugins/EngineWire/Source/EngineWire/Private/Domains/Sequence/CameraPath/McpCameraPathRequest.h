// Copyright (c) 2025 EngineWire Contributors
//
// compile_camera_path and audit_camera_path's shared parts (McpCameraPathRequest.h): the request read and checked, a
// camera's view and lens as the sequence plays it, the model check of one camera and its JSON, and the keys of a path.
#pragma once

#include "CoreMinimal.h"
#include "Domains/Sequence/CameraPath/McpCameraPath.h"
#include "Domains/Sequence/CameraPath/McpCameraPathScene.h"
#include "Domains/Sequence/Planner/McpFlyThroughKeys.h"
#include "Dom/JsonObject.h"
#include "Misc/FrameTime.h"

class AActor;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;
class ULevelSequence;
class UWorld;

namespace McpCameraPath::Request
{
inline constexpr int32 MaxDrift = 24;

double Rounded(double V, double Step = 1000.0);

struct FRequest
{
    UWorld* World = nullptr;
    ULevelSequence* Sequence = nullptr;
    AActor* A = nullptr;
    AActor* B = nullptr;
    FLimits Limits;
    int32 Drift = 2;
};

// What both actions read; false once it has replied.
bool ReadCommon(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                TSharedPtr<FMcpBridgeWebSocket> Socket, TFunctionRef<AActor*(const FString&)> Find, FRequest& Out);

// A camera actor's view at Time as the sequence plays it: its lens's place on it carried with the actor's track.
FTransform ViewAt(ULevelSequence& Sequence, AActor& Camera, FFrameTime Time);

// A cine camera's lens from its focal length over its filmback, any other camera's from its view.
McpFrameShot::FLens LensOf(AActor& Camera);

// The lens at Time as the sequence plays it: the focal length (a cine camera) or field of view it keys there, else LensOf.
McpFrameShot::FLens LensAt(ULevelSequence& Sequence, AActor& Camera, FFrameTime Time);

TSharedPtr<FJsonObject> VerdictJson(const FVerdict& Verdict);

// The display frames the sequence plays Camera over, ascending: those of each active cut to it within the playback
// range (not what plays between its cuts), else the whole playback range when no cut names it. A frame plays in a cut
// when its own tick lies in it (McpAutoEdit::ShownFrom), so the frames compile proves are those audit judges.
TArray<int64> PlayedFrames(ULevelSequence& Sequence, AActor& Camera, UWorld* World);

// The check of a camera over Frames (display frames, ascending, gaps allowed), the subjects drifting up to Drift and held
// within the playback range (they play on before and after the camera's cuts).
FCheck CheckCamera(const FScene& Scene, ULevelSequence& Sequence, AActor& Camera, const TArray<int64>& Frames, int32 Drift);

// safe (proved: the search exhausted over a whole clearance model), unsafe (a failing play) or inconclusive, OutWhy then
// saying what was not covered (the search's limit, the meshes the scene left out, an error).
FString VerdictOf(const FCheck& Checked, const FScene& Scene, FString& OutWhy);

// safe (true only for a proof), drift, states, judged, exhausted, why (inconclusive), trace and failure (unsafe), error.
TSharedPtr<FJsonObject> CheckJson(const FCheck& Checked, int32 Drift, const FScene& Scene);

// A screen position field: true when absent (Out kept) or two numbers within 0.9 of the centre.
bool ReadScreen(const TSharedPtr<FJsonObject>& Payload, const TCHAR* Field, FVector2D& Out);

// A whole-number field from Min to Max into InOut, kept when absent; false with OutError naming the field for a fraction,
// a number out of range or no number at all (each of which the int32 reader turned into a rounded value or the default).
bool ReadWhole(const TSharedPtr<FJsonObject>& Payload, const TCHAR* Field, int32 Min, int32 Max, int32& InOut, FString& OutError);

// The actor keys of the lens path: each sample carried back through the camera component's fixed offset, its rotation
// carried on from the one before so no key spins round.
McpFlyThrough::FFlightKeys KeysOf(const FPath& Path, const AActor* Camera);
} // namespace McpCameraPath::Request
