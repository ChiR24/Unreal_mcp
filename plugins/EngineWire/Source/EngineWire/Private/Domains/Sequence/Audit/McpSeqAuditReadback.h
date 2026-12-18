// Copyright (c) 2025 EngineWire Contributors
//
// audit_sequence's render readback (McpSeqAuditRender.cpp), the parts it is built from: the cameras' lenses and the
// sequence's poses at a frame, the rendered frames on disk, the cuts, and one rendered frame judged against every camera.
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonValue.h"
#include "Engine/Scene.h"
#include "Misc/FrameTime.h"

class AActor;
class ULevelSequence;
class UWorld;

namespace McpSeqAudit::Readback
{
// McpSeqAuditReadback.cpp
AActor* BoundActor(ULevelSequence& Sequence, UWorld* World, const FGuid& Guid);

struct FLensView
{
    FTransform Pose;
    double Fov = 90.0;   // horizontal, degrees
    double Aspect = 0.0; // width over height when the camera constrains it, else 0
    TOptional<FPostProcessSettings> PostProcess; // the lens's own (a cine camera's depth of field), drawn as a render draws it
};

// The camera's view at Time: its lens's place on the actor carried to where the sequence has the actor.
FLensView LensViewAt(ULevelSequence& Sequence, AActor& Camera, FFrameTime Time);

// Drawn with each channel's mean and spread moved onto Reference's (Reinhard et al. 2001's colour transfer).
TArray<FLinearColor> MatchedTo(const TArray<FLinearColor>& Drawn, const TArray<FLinearColor>& Reference);

// The rendered frames in Folder by frame number: the last run of digits in each file's name.
TMap<int64, FString> FramesIn(const FString& Folder);

// The bound actors the sequence's transform tracks move that the request's principal may not change (their labels): the
// render check, which poses them, is refused when there are any.
TArray<FString> PosedOutsideCaller(ULevelSequence& Sequence, UWorld* World);

// The sequence's transform tracks posed at Time on every bound actor, put back when it goes.
class FPosedAt
{
public:
    FPosedAt(ULevelSequence& Sequence, UWorld* World, FFrameTime Time);
    ~FPosedAt();
    FPosedAt(const FPosedAt&) = delete;
    FPosedAt& operator=(const FPosedAt&) = delete;

private:
    TMap<TWeakObjectPtr<AActor>, FTransform> Saved;
};

// McpSeqAuditRenderJudge.cpp
struct FCutRange
{
    AActor* Camera = nullptr;
    FString Label;
    int64 First = 0; // display frames, [First, End)
    int64 End = 0;
};

// The cut track's active cuts within the playback range, in order; OutCameras every camera they bind.
TArray<FCutRange> CutsOf(ULevelSequence& Sequence, UWorld& World, TArray<AActor*>& OutCameras);

TArray<int64> PickFrames(const FCutRange& Cut, const TMap<int64, FString>& Frames);

// One rendered frame drawn again from every camera, posed there: Own the cut camera's LDR-FLIP (-1 when not compared,
// with Why), BestOther the closest other camera's.
struct FJudged
{
    int64 Frame = 0;
    double Own = -1.0, BestOther = TNumericLimits<double>::Max();
    FString BestOtherLabel, Why, File, Expected;
    TArray<TSharedPtr<FJsonValue>> Scores;
};

FJudged JudgeFrame(ULevelSequence& Sequence, UWorld& World, const FCutRange& Cut, const TArray<AActor*>& Cameras, int64 Frame, const FString& File);
} // namespace McpSeqAudit::Readback
