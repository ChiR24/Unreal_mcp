// Copyright (c) 2025 EngineWire Contributors
//
// manage_sequence compile_camera_path and audit_camera_path (McpCameraPath.h): the request read, the level and the
// subjects as the sequence plays them, the route planned in toric space and keyed onto one camera with one cut, and the
// camera as written checked frame by frame by the model checker, the subjects' timing allowed to drift.
#include "Domains/Sequence/Planner/McpCameraPath.h"

#include "Camera/CameraComponent.h"
#include "CineCameraComponent.h"
#include "Domains/Sequence/Cinematics/McpSeqCine.h"
#include "Domains/Sequence/Planner/McpAutoEditPose.h"
#include "Domains/Sequence/Planner/McpCameraPathScene.h"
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

namespace McpCameraPath
{
namespace
{
constexpr int32 MaxDrift = 24;

double Rounded(double V, double Step = 1000.0)
{
    return FMath::RoundToDouble(V * Step) / Step;
}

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
} // namespace

bool Handle(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
            TSharedPtr<FMcpBridgeWebSocket> Socket, TFunctionRef<AActor*(const FString&)> Find)
{
    const double Began = FPlatformTime::Seconds();
    FRequest Request;
    if (!ReadCommon(Bridge, RequestId, Payload, Socket, Find, Request))
    {
        return true;
    }
    ULevelSequence& Sequence = *Request.Sequence;
    UMovieScene* Movie = Sequence.GetMovieScene();
    const FFrameRate Ticks = Movie->GetTickResolution(), Display = Movie->GetDisplayRate();
    const TRange<FFrameNumber> Range = Movie->GetPlaybackRange();
    const double Length = Ticks.AsSeconds(Range.GetUpperBoundValue() - Range.GetLowerBoundValue());
    FProblem Problem;
    Problem.Seconds = Length;
    double FocalLength = 35.0, TurnDegrees = 30.0;
    FString Side, CameraName = TEXT("CameraPath");
    Payload->TryGetNumberField(TEXT("seconds"), Problem.Seconds);
    Payload->TryGetNumberField(TEXT("stepSeconds"), Problem.Step);
    Payload->TryGetNumberField(TEXT("focalLength"), FocalLength);
    Payload->TryGetNumberField(TEXT("maxTurnDegreesPerSecond"), TurnDegrees);
    Payload->TryGetNumberField(TEXT("maxRollDegrees"), Problem.MaxRollDegrees);
    Payload->TryGetStringField(TEXT("side"), Side);
    Payload->TryGetStringField(TEXT("camera"), CameraName);
    bool bDryRun = false;
    Payload->TryGetBoolField(TEXT("dryRun"), bDryRun);
    FString Error;
    if (!ReadScreen(Payload, TEXT("screenA"), Problem.ScreenA) || !ReadScreen(Payload, TEXT("screenB"), Problem.ScreenB))
    {
        Error = TEXT("screenA and screenB are [x, y], each within -0.9 to 0.9 of the frame (-1 left or bottom, 1 right or top).");
    }
    else if (FMath::Abs(Problem.ScreenA.X - Problem.ScreenB.X) < 0.1)
    {
        Error = TEXT("screenA and screenB must stand apart across the frame (by 0.1 or more in x).");
    }
    else if (Problem.Seconds < 0.5 || Problem.Seconds > Length + 1e-6)
    {
        Error = FString::Printf(TEXT("seconds is 0.5 to the playback range's %.2f s."), Length);
    }
    else if (Problem.Step < 0.05 || Problem.Step > 2.0 || FocalLength < 8.0 || FocalLength > 300.0 || TurnDegrees < 1.0 || TurnDegrees > 360.0 ||
             Problem.MaxRollDegrees < 0.0 || Problem.MaxRollDegrees > 45.0)
    {
        Error = TEXT("stepSeconds is 0.05 to 2, focalLength 8 to 300 mm, maxTurnDegreesPerSecond 1 to 360, maxRollDegrees 0 to 45.");
    }
    else if (!Side.IsEmpty() && Side != TEXT("left") && Side != TEXT("right") && Side != TEXT("either"))
    {
        Error = TEXT("side is left, right (of the line from the first subject to the second, seen from above) or either.");
    }
    AActor* Existing = Find(CameraName);
    if (Error.IsEmpty() && Existing && !Existing->FindComponentByClass<UCineCameraComponent>())
    {
        Error = FString::Printf(TEXT("'%s' is no cine camera: name one, or a new name to spawn a CineCameraActor under."), *CameraName);
    }
    if (!Error.IsEmpty())
    {
        Bridge.SendAutomationError(Socket, RequestId, Error, TEXT("INVALID_ARGUMENT"));
        return true;
    }
    Problem.Side = Side == TEXT("left") ? -1 : Side == TEXT("right") ? 1 : 0;
    Problem.MaxTurnPerSecond = FMath::DegreesToRadians(TurnDegrees);
    Problem.Lens = CineLens(FocalLength, Existing);
    TArray<AActor*> Ignored;
    if (Existing)
    {
        Ignored.Add(Existing);
    }
    FScene Scene(*Request.World, Sequence, *Request.A, *Request.B, Ignored, Request.Limits);
    // Where a camera could stand: the subjects' boxes over the path, grown by the farthest the torus reaches.
    FBox Region(ForceInit);
    double Farthest = 0.0;
    const double AlphaAngle = McpToric::Alpha(Problem.ScreenA, Problem.ScreenB, Problem.Lens);
    for (double T = 0.0; T <= Problem.Seconds + 1e-6; T += Problem.Step)
    {
        Region += Scene.BoxAt(0, Scene.TimeAt(T));
        Region += Scene.BoxAt(1, Scene.TimeAt(T));
        FVector A, B;
        Scene.SubjectsAt(Scene.TimeAt(T), A, B);
        Farthest = FMath::Max(Farthest, FVector::Dist(A, B) / FMath::Max(FMath::Sin(AlphaAngle), 0.05));
    }
    const int32 Meshes = Scene.BuildClearance(Region.ExpandBy(Farthest + Request.Limits.Clearance * 4.0));
    FWorld World;
    World.Subjects = [&Scene](double Seconds, FVector& OutA, FVector& OutB) { Scene.SubjectsAt(Scene.TimeAt(Seconds), OutA, OutB); };
    World.Judge = [&Scene, &Problem](const FVector& Location, const FQuat& Rotation, double Seconds) {
        return Scene.Judge(Location, Rotation, Problem.Lens, Scene.TimeAt(Seconds));
    };
    const FPath Path = Plan(World, Problem);
    TSharedPtr<FJsonObject> Solver = MakeShared<FJsonObject>();
    Solver->SetStringField(TEXT("method"), TEXT("dynamic programming over toric coordinates in time"));
    Solver->SetNumberField(TEXT("states"), Path.States);
    Solver->SetNumberField(TEXT("blocked"), Path.Blocked);
    Solver->SetNumberField(TEXT("clearanceMeshes"), Meshes);
    Solver->SetNumberField(TEXT("alphaDegrees"), Rounded(FMath::RadiansToDegrees(AlphaAngle), 10.0));
    if (!Path.Error.IsEmpty())
    {
        TSharedPtr<FJsonObject> Details = McpHandlerUtils::CreateResultObject();
        Details->SetObjectField(TEXT("solver"), Solver);
        Details->SetNumberField(TEXT("blockedAtSeconds"), Rounded(Path.BlockedAt, 100.0));
        SendStandardErrorResponse(&Bridge, Socket, RequestId, TEXT("NO_SAFE_PATH"), Path.Error + TEXT("; nothing changed."), Details);
        return true;
    }
    Solver->SetNumberField(TEXT("cost"), Rounded(Path.Cost));
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("camera"), CameraName);
    Result->SetStringField(TEXT("side"), Path.Side > 0 ? TEXT("right") : TEXT("left"));
    Result->SetNumberField(TEXT("seconds"), Rounded(Problem.Seconds, 100.0));
    Result->SetNumberField(TEXT("samples"), Path.Samples.Num());
    double MinClearance = TNumericLimits<double>::Max(), MaxOccluded = 0.0, MaxRoll = 0.0, Travel = 0.0;
    for (int32 I = 0; I < Path.Samples.Num(); ++I)
    {
        const FPathSample& Sample = Path.Samples[I];
        MinClearance = FMath::Min(MinClearance, Sample.Verdict.Clearance);
        MaxOccluded = FMath::Max(MaxOccluded, Sample.Verdict.Occluded);
        MaxRoll = FMath::Max(MaxRoll, FMath::Abs(Sample.Rotation.Rotator().Roll));
        Travel += I > 0 ? FVector::Dist(Sample.Location, Path.Samples[I - 1].Location) : 0.0;
    }
    Result->SetNumberField(TEXT("minClearanceCm"), Rounded(FMath::Min(MinClearance, 1e6), 10.0));
    Result->SetNumberField(TEXT("maxOccluded"), Rounded(MaxOccluded));
    Result->SetNumberField(TEXT("maxRollDegrees"), Rounded(MaxRoll, 10.0));
    Result->SetNumberField(TEXT("travelCm"), FMath::RoundToDouble(Travel));
    Result->SetObjectField(TEXT("solver"), Solver);
    Result->SetBoolField(TEXT("dryRun"), bDryRun);
    if (bDryRun)
    {
        Result->SetNumberField(TEXT("ms"), FMath::RoundToDouble((FPlatformTime::Seconds() - Began) * 1000.0));
        Bridge.SendAutomationResponse(Socket, RequestId, true,
            FString::Printf(TEXT("Would fly %s on the %s of the line over %.1f s: %d samples, never nearer than %.0f cm, at most %.0f%% of a subject hidden."),
                            *CameraName, Path.Side > 0 ? TEXT("right") : TEXT("left"), Problem.Seconds, Path.Samples.Num(), MinClearance, MaxOccluded * 100.0),
            Result);
        return true;
    }
    McpFlyThrough::FFlyCamera Camera;
    Camera.Label = CameraName;
    Camera.Actor = Existing;
    Camera.bOnlyCut = true;
    FString Code;
    if (!McpFlyThrough::WriteFlight(Sequence, Camera, KeysOf(Path), Result, Code, Error))
    {
        Bridge.SendAutomationError(Socket, RequestId, Error, Code);
        return true;
    }
    if (UCineCameraComponent* Cine = Camera.Actor ? Camera.Actor->FindComponentByClass<UCineCameraComponent>() : nullptr)
    {
        Cine->Modify();
        Cine->SetCurrentFocalLength(static_cast<float>(FocalLength));
        Cine->FocusSettings.FocusMethod = ECameraFocusMethod::Tracking;
        Cine->FocusSettings.TrackingFocusSettings.ActorToTrack = Request.A;
    }
    // The proof: the camera as the sequence now plays it, every display frame, the subjects drifting.
    const int64 First = FFrameRate::TransformTime(FFrameTime(Range.GetLowerBoundValue()), Ticks, Display).RoundToFrame().Value;
    const int64 End = First + FMath::Max<int64>(1, FMath::RoundToInt64(Problem.Seconds * Display.AsDecimal()));
    const FCheck Proof = CheckCamera(Scene, Sequence, *Camera.Actor, First, End, Request.Drift);
    // How far the written framing strays from the asked one (keys are toric samples; Sequencer blends between them).
    double Stray = 0.0;
    int64 StrayFrame = First;
    const McpFrameShot::FLens Lens = LensOf(*Camera.Actor);
    for (int64 Frame = First; Frame < End; ++Frame)
    {
        const FFrameTime Time = FFrameRate::TransformTime(FFrameTime(FFrameNumber(static_cast<int32>(Frame))), Display, Ticks);
        const FTransform View = ViewAt(Sequence, *Camera.Actor, Time);
        FVector A, B;
        Scene.SubjectsAt(Time, A, B);
        FVector2D SA, SB;
        if (McpFrameShot::Project(A, View.GetLocation(), View.Rotator(), Lens, SA) && McpFrameShot::Project(B, View.GetLocation(), View.Rotator(), Lens, SB))
        {
            const double Off = FMath::Max(FVector2D::Distance(SA, Problem.ScreenA), FVector2D::Distance(SB, Problem.ScreenB));
            if (Off > Stray)
            {
                Stray = Off;
                StrayFrame = Frame;
            }
        }
    }
    Result->SetNumberField(TEXT("framingStray"), Rounded(Stray));
    Result->SetNumberField(TEXT("framingStrayFrame"), static_cast<double>(StrayFrame));
    Result->SetObjectField(TEXT("proof"), CheckJson(Proof, Request.Drift));
    Result->SetStringField(TEXT("verdict"), Proof.bSafe && Proof.Error.IsEmpty() ? TEXT("pass") : TEXT("fail"));
    Result->SetNumberField(TEXT("ms"), FMath::RoundToDouble((FPlatformTime::Seconds() - Began) * 1000.0));
    Bridge.SendAutomationResponse(Socket, RequestId, true,
        FString::Printf(TEXT("Flew %s on the %s of the line over %.1f s with no cut, %d keys; checked over %d states (drift %d): %s."), *CameraName,
                        Path.Side > 0 ? TEXT("right") : TEXT("left"), Problem.Seconds, Path.Samples.Num(), Proof.States, Request.Drift,
                        Proof.bSafe ? TEXT("safe throughout") : *FString::Printf(TEXT("unsafe at frame %d (%s)"), Proof.Trace.Num() ? Proof.Trace.Last().Frame : 0, *Proof.Failure.Kind)),
        Result);
    return true;
}

bool HandleAudit(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                 TSharedPtr<FMcpBridgeWebSocket> Socket, TFunctionRef<AActor*(const FString&)> Find)
{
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
