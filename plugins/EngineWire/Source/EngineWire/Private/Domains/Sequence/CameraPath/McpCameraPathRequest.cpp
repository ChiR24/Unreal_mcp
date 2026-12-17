// Copyright (c) 2025 EngineWire Contributors
//
// compile_camera_path and audit_camera_path's shared parts (McpCameraPathRequest.h): the request read and checked, a
// camera's view and lens as the sequence plays it, the model check of one camera and its JSON, and the keys of a path.
#include "Domains/Sequence/CameraPath/McpCameraPathRequest.h"

#include "Camera/CameraComponent.h"
#include "CineCameraComponent.h"
#include "Domains/Sequence/Cinematics/McpSeqCine.h"
#include "Domains/Sequence/Planner/McpAutoEditPose.h"
#include "Domains/Sequence/Planner/McpFlyThroughKeys.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpResponses.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "GameFramework/Actor.h"
#include "HAL/PlatformTime.h"
#include "LevelSequence.h"
#include "MovieScene.h"
#include "MovieSceneTimeHelpers.h"
#include "Sections/MovieSceneCameraCutSection.h"
#include "Tracks/MovieSceneCameraCutTrack.h"

namespace McpCameraPath::Request
{
double Rounded(double V, double Step)
{
    return FMath::RoundToDouble(V * Step) / Step;
}

// What both actions read; false once it has replied.
bool ReadCommon(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                TSharedPtr<FMcpBridgeWebSocket> Socket, TFunctionRef<AActor*(const FString&)> Find, FRequest& Out)
{
    Out.World = McpHandlerUtils::GetEditorWorld();
    if (!Out.World || McpHandlerUtils::IsPlaySessionRunning())
    {
        Bridge.SendAutomationError(Socket, RequestId, TEXT("Needs the editor world with Play In Editor stopped."), TEXT("NO_WORLD"));
        return false;
    }
    Out.Sequence = McpSequenceCinematics::LoadSequenceOrSend(Bridge, Socket, RequestId, Payload);
    if (!Out.Sequence)
    {
        return false;
    }
    const TArray<FString> Names = McpHandlerUtils::GetStringArrayField(Payload, TEXT("subjects"));
    if (Names.Num() != 2)
    {
        Bridge.SendAutomationError(Socket, RequestId, TEXT("subjects names the two actors the camera holds, the first on screenA, the second on screenB."), TEXT("INVALID_ARGUMENT"));
        return false;
    }
    Out.A = Find(Names[0]);
    Out.B = Find(Names[1]);
    if (!Out.A || !Out.B || Out.A == Out.B)
    {
        SendStandardErrorResponse(&Bridge, Socket, RequestId, TEXT("ACTOR_NOT_FOUND"),
                                  FString::Printf(TEXT("%s is not an actor in the open level; nothing changed."), *(Out.A ? Names[1] : Names[0])));
        return false;
    }
    Payload->TryGetNumberField(TEXT("clearanceCm"), Out.Limits.Clearance);
    Payload->TryGetNumberField(TEXT("maxOccluded"), Out.Limits.MaxOccluded);
    Payload->TryGetNumberField(TEXT("drift"), Out.Drift);
    FString Error;
    if (Out.Limits.Clearance < 5.0 || Out.Limits.Clearance > 500.0)
    {
        Error = TEXT("clearanceCm is 5 to 500.");
    }
    else if (Out.Limits.MaxOccluded < 0.0 || Out.Limits.MaxOccluded > 1.0)
    {
        Error = TEXT("maxOccluded is a share, 0 to 1.");
    }
    else if (Out.Drift < 0 || Out.Drift > MaxDrift)
    {
        Error = FString::Printf(TEXT("drift is 0 to %d frames."), MaxDrift);
    }
    if (!Error.IsEmpty())
    {
        Bridge.SendAutomationError(Socket, RequestId, Error, TEXT("INVALID_ARGUMENT"));
        return false;
    }
    return true;
}

// A camera actor's view at Time as the sequence plays it: its lens's place on it carried with the actor's track.
FTransform ViewAt(ULevelSequence& Sequence, AActor& Camera, FFrameTime Time)
{
    const FTransform Pose = McpAutoEdit::PoseAt(McpAutoEdit::TrackOf(Sequence, Camera), Time);
    const UCameraComponent* Lens = Camera.FindComponentByClass<UCameraComponent>();
    return Lens ? Lens->GetComponentTransform().GetRelativeTransform(Camera.GetActorTransform()) * Pose : Pose;
}

McpFrameShot::FLens LensOf(AActor& Camera)
{
    // A cine camera's lens is its focal length over its filmback: its field of view field is brought up to date only
    // when it ticks, which an editor level out of Play does not do for a lens just set.
    if (const UCineCameraComponent* Cine = Camera.FindComponentByClass<UCineCameraComponent>())
    {
        return CineLens(Cine->CurrentFocalLength, &Camera);
    }
    if (UCameraComponent* Lens = Camera.FindComponentByClass<UCameraComponent>())
    {
        FMinimalViewInfo View;
        Lens->GetCameraView(0.f, View);
        McpFrameShot::FLens Out;
        Out.TanHalfH = FMath::Tan(FMath::DegreesToRadians(static_cast<double>(View.FOV)) / 2.0);
        Out.TanHalfV = Out.TanHalfH / FMath::Max(static_cast<double>(View.AspectRatio), 0.1);
        return Out;
    }
    return McpFrameShot::FLens();
}

McpFrameShot::FLens LensAt(ULevelSequence& Sequence, AActor& Camera, FFrameTime Time)
{
    double Keyed = 0.0;
    const bool bCine = Camera.FindComponentByClass<UCineCameraComponent>() != nullptr;
    const FName Property = bCine ? GET_MEMBER_NAME_CHECKED(UCineCameraComponent, CurrentFocalLength) : GET_MEMBER_NAME_CHECKED(UCameraComponent, FieldOfView);
    if (!McpAutoEdit::KeyedFloatAt(Sequence, Camera, Property, Time, Keyed) || Keyed <= 0.0)
    {
        return LensOf(Camera);
    }
    if (bCine)
    {
        return CineLens(Keyed, &Camera);
    }
    McpFrameShot::FLens Out = LensOf(Camera); // the keyed field of view across, the frame's shape kept
    const double Aspect = Out.TanHalfH / FMath::Max(Out.TanHalfV, 1e-6);
    Out.TanHalfH = FMath::Tan(FMath::DegreesToRadians(Keyed) / 2.0);
    Out.TanHalfV = Out.TanHalfH / Aspect;
    return Out;
}

TSharedPtr<FJsonObject> VerdictJson(const FVerdict& Verdict)
{
    TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetStringField(TEXT("kind"), Verdict.Kind);
    Out->SetStringField(TEXT("detail"), Verdict.Detail);
    if (Verdict.Clearance < 1e9)
    {
        Out->SetNumberField(TEXT("clearanceCm"), Rounded(Verdict.Clearance, 10.0));
    }
    Out->SetNumberField(TEXT("occluded"), Rounded(Verdict.Occluded));
    return Out;
}

// The check of a camera between First and End (display frames, the sequence's), the subjects drifting up to Drift.
FCheck CheckCamera(const FScene& Scene, ULevelSequence& Sequence, AActor& Camera, int64 First, int64 End, int32 Drift)
{
    TArray<int64> Frames;
    for (int64 Frame = First; Frame < End; ++Frame)
    {
        Frames.Add(Frame);
    }
    return CheckCamera(Scene, Sequence, Camera, Frames, Drift);
}

FCheck CheckCamera(const FScene& Scene, ULevelSequence& Sequence, AActor& Camera, const TArray<int64>& Frames, int32 Drift)
{
    const UMovieScene* Movie = Sequence.GetMovieScene();
    const FFrameRate Ticks = Movie->GetTickResolution(), Display = Movie->GetDisplayRate();
    const auto TimeOf = [&](int64 Frame) { return FFrameRate::TransformTime(FFrameTime(FFrameNumber(static_cast<int32>(Frame))), Display, Ticks); };
    FCheckModel Model;
    Model.Frames = Frames.Num();
    Model.Drift = Drift;
    for (int32 I = 0; I + 1 < Frames.Num(); ++I)
    {
        Model.Steps.Add(static_cast<int32>(FMath::Min<int64>(FMath::Max(1, Drift), FMath::Max<int64>(1, Frames[I + 1] - Frames[I]))));
    }
    // The camera and its lens as the sequence plays them at the frame; the subjects Drift frames off, inside playback.
    Model.Judge = [&](int32 Index, int32 DriftNow) {
        const FFrameTime Time = TimeOf(Frames[Index]);
        const FTransform View = ViewAt(Sequence, Camera, Time);
        return Scene.Judge(View.GetLocation(), View.GetRotation(), LensAt(Sequence, Camera, Time), Scene.ClampToPlayback(TimeOf(Frames[Index] + DriftNow)));
    };
    FCheck Out = Check(Model);
    for (FTraceStep& Step : Out.Trace)
    {
        Step.Frame = static_cast<int32>(Frames[Step.Frame]); // the sequence's own frame numbers
    }
    return Out;
}

FString VerdictOf(const FCheck& Checked, const FScene& Scene, FString& OutWhy)
{
    if (Checked.Trace.Num() > 0 && Scene.Unmeasured().IsEmpty())
    {
        return TEXT("unsafe"); // a failing play in the whole measured scene is the counterexample
    }
    OutWhy = !Checked.Error.IsEmpty() ? Checked.Error
             : !Checked.bExhausted ? FString::Printf(TEXT("the search stopped at its limit of %d states before every frame and drift was reached"), Checked.States)
                                   : Scene.Unmeasured();
    return OutWhy.IsEmpty() ? (Checked.Trace.Num() > 0 ? TEXT("unsafe") : TEXT("safe")) : TEXT("inconclusive");
}

TSharedPtr<FJsonObject> CheckJson(const FCheck& Checked, int32 Drift, const FScene& Scene)
{
    FString Why;
    TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetBoolField(TEXT("safe"), VerdictOf(Checked, Scene, Why) == TEXT("safe"));
    Out->SetNumberField(TEXT("drift"), Drift);
    Out->SetNumberField(TEXT("states"), Checked.States);
    Out->SetNumberField(TEXT("judged"), Checked.Judged);
    Out->SetBoolField(TEXT("exhausted"), Checked.bExhausted);
    if (!Why.IsEmpty())
    {
        Out->SetStringField(TEXT("why"), Why);
    }
    if (Checked.Trace.Num() > 0)
    {
        TArray<TSharedPtr<FJsonValue>> Steps;
        for (const FTraceStep& Step : Checked.Trace)
        {
            TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
            Row->SetNumberField(TEXT("frame"), Step.Frame);
            Row->SetNumberField(TEXT("drift"), Step.Drift);
            Steps.Add(MakeShared<FJsonValueObject>(Row));
        }
        Out->SetArrayField(TEXT("trace"), Steps);
        TSharedPtr<FJsonObject> Failure = VerdictJson(Checked.Failure);
        Failure->SetNumberField(TEXT("frame"), Checked.Trace.Last().Frame);
        Failure->SetNumberField(TEXT("drift"), Checked.Trace.Last().Drift);
        Out->SetObjectField(TEXT("failure"), Failure);
    }
    if (!Checked.Error.IsEmpty())
    {
        Out->SetStringField(TEXT("error"), Checked.Error);
    }
    return Out;
}

bool ReadScreen(const TSharedPtr<FJsonObject>& Payload, const TCHAR* Field, FVector2D& Out)
{
    const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
    if (!Payload->TryGetArrayField(Field, Values))
    {
        return true;
    }
    if (Values->Num() != 2)
    {
        return false;
    }
    Out = FVector2D((*Values)[0]->AsNumber(), (*Values)[1]->AsNumber());
    return FMath::Abs(Out.X) <= 0.9 && FMath::Abs(Out.Y) <= 0.9;
}

// The actor keys of the lens path: the planner solves where the lens must be, while the track keys the actor.
McpFlyThrough::FFlightKeys KeysOf(const FPath& Path, const AActor* Camera)
{
    const UCameraComponent* Lens = Camera ? Camera->FindComponentByClass<UCameraComponent>() : nullptr;
    const FTransform LensOffset = Lens ? Lens->GetComponentTransform().GetRelativeTransform(Camera->GetActorTransform()) : FTransform::Identity;
    const FTransform LensToActor = LensOffset.Inverse();
    McpFlyThrough::FFlightKeys Keys;
    for (const FPathSample& Sample : Path.Samples)
    {
        const FTransform ActorPose = LensToActor * FTransform(Sample.Rotation, Sample.Location);
        FRotator Rotation = ActorPose.GetRotation().Rotator();
        if (Keys.Rotations.Num() > 0)
        {
            const FRotator& Before = Keys.Rotations.Last();
            Rotation.Yaw = Before.Yaw + FRotator::NormalizeAxis(Rotation.Yaw - Before.Yaw);
            Rotation.Roll = Before.Roll + FRotator::NormalizeAxis(Rotation.Roll - Before.Roll);
            Rotation.Pitch = Before.Pitch + FRotator::NormalizeAxis(Rotation.Pitch - Before.Pitch);
        }
        Keys.Times.Add(Sample.Seconds);
        Keys.Locations.Add(ActorPose.GetLocation());
        Keys.Rotations.Add(Rotation);
    }
    return Keys;
}
} // namespace McpCameraPath::Request
