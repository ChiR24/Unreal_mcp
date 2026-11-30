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
    if (!Out.World || GEditor->PlayWorld)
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
    const UMovieScene* Movie = Sequence.GetMovieScene();
    const FFrameRate Ticks = Movie->GetTickResolution(), Display = Movie->GetDisplayRate();
    const McpFrameShot::FLens Lens = LensOf(Camera);
    const auto TimeOf = [&](int64 Frame) { return FFrameRate::TransformTime(FFrameTime(FFrameNumber(static_cast<int32>(Frame))), Display, Ticks); };
    FCheckModel Model;
    Model.Frames = static_cast<int32>(End - First);
    Model.Drift = Drift;
    Model.Judge = [&, First, End](int32 Frame, int32 DriftNow) {
        const FTransform View = ViewAt(Sequence, Camera, TimeOf(First + Frame));
        const int64 SubjectFrame = FMath::Clamp<int64>(First + Frame + DriftNow, First, End - 1);
        return Scene.Judge(View.GetLocation(), View.GetRotation(), Lens, TimeOf(SubjectFrame));
    };
    FCheck Out = Check(Model);
    for (FTraceStep& Step : Out.Trace)
    {
        Step.Frame += static_cast<int32>(First); // the sequence's own frame numbers
    }
    return Out;
}

TSharedPtr<FJsonObject> CheckJson(const FCheck& Checked, int32 Drift)
{
    TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetBoolField(TEXT("safe"), Checked.bSafe);
    Out->SetNumberField(TEXT("drift"), Drift);
    Out->SetNumberField(TEXT("states"), Checked.States);
    Out->SetNumberField(TEXT("judged"), Checked.Judged);
    Out->SetBoolField(TEXT("exhausted"), Checked.bExhausted);
    if (!Checked.bSafe && Checked.Trace.Num() > 0)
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

// The keys: each sample's place, its rotation carried on from the one before so no key spins round.
McpFlyThrough::FFlightKeys KeysOf(const FPath& Path)
{
    McpFlyThrough::FFlightKeys Keys;
    for (const FPathSample& Sample : Path.Samples)
    {
        FRotator Rotation = Sample.Rotation.Rotator();
        if (Keys.Rotations.Num() > 0)
        {
            const FRotator& Before = Keys.Rotations.Last();
            Rotation.Yaw = Before.Yaw + FRotator::NormalizeAxis(Rotation.Yaw - Before.Yaw);
            Rotation.Roll = Before.Roll + FRotator::NormalizeAxis(Rotation.Roll - Before.Roll);
            Rotation.Pitch = Before.Pitch + FRotator::NormalizeAxis(Rotation.Pitch - Before.Pitch);
        }
        Keys.Times.Add(Sample.Seconds);
        Keys.Locations.Add(Sample.Location);
        Keys.Rotations.Add(Rotation);
    }
    return Keys;
}
} // namespace McpCameraPath::Request
