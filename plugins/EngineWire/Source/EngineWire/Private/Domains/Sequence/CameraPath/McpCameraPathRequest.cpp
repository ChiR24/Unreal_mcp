// Copyright (c) 2025 EngineWire Contributors
//
// compile_camera_path and audit_camera_path's shared parts (McpCameraPathRequest.h): the request read and checked, a
// camera's view and lens as the sequence plays it, and the keys of a path (the model check of one camera is in
// McpCameraPathProof.cpp).
#include "Domains/Sequence/CameraPath/McpCameraPathRequest.h"

#include "Camera/CameraComponent.h"
#include "CineCameraComponent.h"
#include "Domains/Sequence/Cinematics/McpSeqCine.h"
#include "Domains/Sequence/Planner/McpAutoEditPose.h"
#include "Domains/Sequence/Planner/McpFlyThroughKeys.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonNumbers.h"
#include "Foundation/BridgeHelpers/Responses/McpResponses.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "GameFramework/Actor.h"
#include "LevelSequence.h"
#include "MovieScene.h"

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
    FString Error;
    if (Out.Limits.Clearance < 5.0 || Out.Limits.Clearance > 500.0)
    {
        Error = TEXT("clearanceCm is 5 to 500.");
    }
    else if (Out.Limits.MaxOccluded < 0.0 || Out.Limits.MaxOccluded > 1.0)
    {
        Error = TEXT("maxOccluded is a share, 0 to 1.");
    }
    else
    {
        ReadWhole(Payload, TEXT("drift"), 0, MaxDrift, Out.Drift, Error);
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
    const UCineCameraComponent* Cine = Camera.FindComponentByClass<UCineCameraComponent>();
    const FName Property = Cine ? GET_MEMBER_NAME_CHECKED(UCineCameraComponent, CurrentFocalLength) : GET_MEMBER_NAME_CHECKED(UCameraComponent, FieldOfView);
    if (!McpAutoEdit::KeyedFloatAt(Sequence, Camera, Property, Time, Keyed) || (!Cine && Keyed <= 0.0))
    {
        return LensOf(Camera);
    }
    if (Cine) // the keyed length held to the lens's range, as playback holds it: one of zero or less plays the shortest
    {
        return CineLens(McpAutoEdit::PlayedFocalLength(Cine->LensSettings, Keyed), &Camera);
    }
    McpFrameShot::FLens Out = LensOf(Camera); // the keyed field of view across, the frame's shape kept
    const double Aspect = Out.TanHalfH / FMath::Max(Out.TanHalfV, 1e-6);
    Out.TanHalfH = FMath::Tan(FMath::DegreesToRadians(Keyed) / 2.0);
    Out.TanHalfV = Out.TanHalfH / Aspect;
    return Out;
}

bool ReadScreen(const TSharedPtr<FJsonObject>& Payload, const TCHAR* Field, FVector2D& Out)
{
    const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
    if (!Payload->TryGetArrayField(Field, Values))
    {
        return true;
    }
    if (!McpIsJsonFloatArray(*Values, 2)) // AsNumber reads a string as 0, the centre
    {
        return false;
    }
    Out = FVector2D((*Values)[0]->AsNumber(), (*Values)[1]->AsNumber());
    return FMath::Abs(Out.X) <= 0.9 && FMath::Abs(Out.Y) <= 0.9;
}

bool ReadWhole(const TSharedPtr<FJsonObject>& Payload, const TCHAR* Field, int32 Min, int32 Max, int32& InOut, FString& OutError)
{
    const TSharedPtr<FJsonValue> Value = Payload->TryGetField(Field);
    if (!Value.IsValid() || Value->IsNull())
    {
        return true;
    }
    const double Number = Value->Type == EJson::Number ? Value->AsNumber() : -TNumericLimits<double>::Max();
    if (Number < Min || Number > Max || Number != FMath::FloorToDouble(Number))
    {
        OutError = FString::Printf(TEXT("%s is a whole number from %d to %d."), Field, Min, Max);
        return false;
    }
    InOut = static_cast<int32>(Number);
    return true;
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
