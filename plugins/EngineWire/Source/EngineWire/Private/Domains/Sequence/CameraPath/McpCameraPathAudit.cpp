// Copyright (c) 2025 EngineWire Contributors
//
// manage_sequence audit_camera_path (McpCameraPath.h): a camera as the sequence plays it over the frames it is cut to,
// checked frame by frame by the model checker with the subjects' timing allowed to drift.
#include "Domains/Sequence/CameraPath/McpCameraPath.h"
#include "Domains/Sequence/CameraPath/McpCameraPathRequest.h"

#include "Camera/CameraComponent.h"
#include "Domains/Sequence/Cinematics/McpSeqCine.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpResponses.h"
#include "GameFramework/Actor.h"
#include "HAL/PlatformTime.h"
#include "LevelSequence.h"
#include "MovieScene.h"
#include "MovieSceneTimeHelpers.h"
#include "Sections/MovieSceneCameraCutSection.h"
#include "Tracks/MovieSceneCameraCutTrack.h"

namespace McpCameraPath
{
bool HandleAudit(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                 TSharedPtr<FMcpBridgeWebSocket> Socket, TFunctionRef<AActor*(const FString&)> Find)
{
    using namespace McpCameraPath::Request;
    const double Began = FPlatformTime::Seconds();
    FRequest Request;
    if (!ReadCommon(Bridge, RequestId, Payload, Socket, Find, Request))
    {
        return true;
    }
    FString CameraName;
    Payload->TryGetStringField(TEXT("camera"), CameraName);
    AActor* Camera = CameraName.IsEmpty() ? nullptr : Find(CameraName);
    if (!Camera || !Camera->FindComponentByClass<UCameraComponent>())
    {
        SendStandardErrorResponse(&Bridge, Socket, RequestId, TEXT("ACTOR_NOT_FOUND"),
                                  FString::Printf(TEXT("camera names the camera actor to check; '%s' is no camera in the open level."), *CameraName));
        return true;
    }
    ULevelSequence& Sequence = *Request.Sequence;
    UMovieScene* Movie = Sequence.GetMovieScene();
    const FFrameRate Ticks = Movie->GetTickResolution(), Display = Movie->GetDisplayRate();
    // The frames the camera is cut to, else the whole playback range.
    TRange<FFrameNumber> Range = TRange<FFrameNumber>::Empty();
    const FGuid Binding = McpSequenceCinematics::FindExistingBinding(&Sequence, Camera, Request.World);
    if (const UMovieSceneCameraCutTrack* Cuts = Cast<UMovieSceneCameraCutTrack>(Movie->GetCameraCutTrack()))
    {
        for (const UMovieSceneSection* Section : Cuts->GetAllSections())
        {
            const UMovieSceneCameraCutSection* Cut = Cast<UMovieSceneCameraCutSection>(Section);
            if (Cut && Cut->IsActive() && Binding.IsValid() && Cut->GetCameraBindingID().GetGuid() == Binding)
            {
                Range = Range.IsEmpty() ? Cut->GetRange() : TRange<FFrameNumber>::Hull(Range, Cut->GetRange());
            }
        }
    }
    Range = TRange<FFrameNumber>::Intersection(Range.IsEmpty() ? Movie->GetPlaybackRange() : Range, Movie->GetPlaybackRange());
    if (Range.IsEmpty() || !Range.HasLowerBound() || !Range.HasUpperBound())
    {
        Bridge.SendAutomationError(Socket, RequestId, TEXT("The sequence plays no frames for the camera."), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    const int64 First = FFrameRate::TransformTime(FFrameTime(UE::MovieScene::DiscreteInclusiveLower(Range)), Ticks, Display).RoundToFrame().Value;
    const int64 End = FFrameRate::TransformTime(FFrameTime(UE::MovieScene::DiscreteExclusiveUpper(Range)), Ticks, Display).RoundToFrame().Value;
    FScene Scene(*Request.World, Sequence, *Request.A, *Request.B, {Camera}, Request.Limits);
    FBox Region(ForceInit);
    for (int64 Frame = First; Frame < End; ++Frame)
    {
        const FFrameTime Time = FFrameRate::TransformTime(FFrameTime(FFrameNumber(static_cast<int32>(Frame))), Display, Ticks);
        Region += ViewAt(Sequence, *Camera, Time).GetLocation();
        Region += Scene.BoxAt(0, Time);
        Region += Scene.BoxAt(1, Time);
    }
    const int32 Meshes = Scene.BuildClearance(Region.ExpandBy(Request.Limits.Clearance * 4.0));
    const FCheck Result = CheckCamera(Scene, Sequence, *Camera, First, End, Request.Drift);
    if (!Result.Error.IsEmpty())
    {
        Bridge.SendAutomationError(Socket, RequestId, Result.Error, TEXT("INTERNAL_ERROR"));
        return true;
    }
    TSharedPtr<FJsonObject> Out = CheckJson(Result, Request.Drift);
    Out->SetStringField(TEXT("verdict"), Result.bSafe ? TEXT("safe") : TEXT("unsafe"));
    Out->SetStringField(TEXT("camera"), Camera->GetActorLabel());
    Out->SetNumberField(TEXT("firstFrame"), static_cast<double>(First));
    Out->SetNumberField(TEXT("endFrame"), static_cast<double>(End));
    Out->SetNumberField(TEXT("clearanceMeshes"), Meshes);
    Out->SetNumberField(TEXT("ms"), FMath::RoundToDouble((FPlatformTime::Seconds() - Began) * 1000.0));
    Bridge.SendAutomationResponse(Socket, RequestId, true,
        Result.bSafe ? FString::Printf(TEXT("%s is safe over frames %lld-%lld with the subjects drifting up to %d frames (%d states)."), *Camera->GetActorLabel(), First, End - 1, Request.Drift, Result.States)
                     : FString::Printf(TEXT("%s fails at frame %d (drift %d): %s; the shortest failing play is %d steps."), *Camera->GetActorLabel(), Result.Trace.Last().Frame,
                                       Result.Trace.Last().Drift, *Result.Failure.Detail, Result.Trace.Num()),
        Out);
    return true;
}
} // namespace McpCameraPath
