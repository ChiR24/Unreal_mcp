// Copyright (c) 2025 EngineWire Contributors
//
// manage_sequence compile_camera_path and audit_camera_path (McpCameraPath.h): the request read, the level and the
// subjects as the sequence plays them, the route planned in toric space and keyed onto one camera with one cut, and the
// camera as written checked frame by frame by the model checker, the subjects' timing allowed to drift.
#include "Domains/Sequence/CameraPath/McpCameraPath.h"
#include "Domains/Sequence/CameraPath/McpCameraPathRequest.h"

#include "Camera/CameraComponent.h"
#include "CineCameraActor.h"
#include "CineCameraComponent.h"
#include "Domains/Sequence/Cinematics/McpSeqCine.h"
#include "Domains/Sequence/Planner/McpAutoEditPose.h"
#include "Domains/Sequence/CameraPath/McpCameraPathScene.h"
#include "Domains/Sequence/Coverage/McpCoverageWrite.h"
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
bool Handle(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
            TSharedPtr<FMcpBridgeWebSocket> Socket, TFunctionRef<AActor*(const FString&)> Find)
{
    using namespace McpCameraPath::Request;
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
    // The range in whole display frames, as the path is keyed and proved: a key on the last frame grows the range by a
    // tick to hold it (add_keyframe), which is no time to fly over and would add a sample.
    const FFrameNumber FirstShown = FFrameRate::TransformTime(FFrameTime(Range.GetLowerBoundValue()), Ticks, Display).RoundToFrame();
    const FFrameNumber EndShown = FFrameRate::TransformTime(FFrameTime(Range.GetUpperBoundValue()), Ticks, Display).RoundToFrame();
    const double Length = Display.AsSeconds(FFrameTime(EndShown - FirstShown));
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
    else if (GridStates(Problem) > MaxGridStates) // each state is judged on this thread (clearance, 18 sight lines): bounded before any is
    {
        Error = FString::Printf(TEXT("%.2f s sampled every %.2f s is %lld grid states to plan, over the %lld one call plans: raise stepSeconds to about %.2f, or "
                                     "shorten seconds."), Problem.Seconds, Problem.Step, GridStates(Problem), MaxGridStates,
                                FMath::CeilToDouble(Problem.Step * GridStates(Problem) / MaxGridStates * 100.0) / 100.0);
    }
    else if (!Side.IsEmpty() && Side != TEXT("left") && Side != TEXT("right") && Side != TEXT("either"))
    {
        Error = TEXT("side is left, right (of the line from the first subject to the second, seen from above) or either.");
    }
    else if ((Side == TEXT("left") && Problem.ScreenA.X < Problem.ScreenB.X) || (Side == TEXT("right") && Problem.ScreenA.X > Problem.ScreenB.X))
    {
        // Seen from the right of the line from A to B, A stands left of B in the frame; from the left, right of it.
        const bool bLeft = Side == TEXT("left");
        Error = FString::Printf(TEXT("side %s cannot frame the first subject %s of the second: from the %s of the line from the first subject to the second ")
                                    TEXT("it stands on the %s of the frame, and holding it %s would turn the camera upside down. Ask for side %s, or swap screenA and screenB."),
                                *Side, bLeft ? TEXT("left") : TEXT("right"), *Side, bLeft ? TEXT("right") : TEXT("left"),
                                bLeft ? TEXT("left") : TEXT("right"), bLeft ? TEXT("right") : TEXT("left"));
    }
    AActor* Existing = Find(CameraName);
    // The lens the flight is flown through: the named camera's, else the one a new cine camera is spawned with.
    const UCineCameraComponent* Cine = Existing ? Existing->FindComponentByClass<UCineCameraComponent>()
                                                : GetDefault<ACineCameraActor>()->GetCineCameraComponent();
    if (Error.IsEmpty() && Existing && !Cine)
    {
        Error = FString::Printf(TEXT("'%s' is no cine camera: name one, or a new name to spawn a CineCameraActor under."), *CameraName);
    }
    else if (Error.IsEmpty() && Existing && (Existing == Request.A || Existing == Request.B))
    {
        // Its track would be replaced by the camera's while the plan and the proof read the motion it had as a subject.
        Error = FString::Printf(TEXT("'%s' is one of the subjects: name another camera, or a new name to spawn one under."), *CameraName);
    }
    else if (Error.IsEmpty() && Cine && McpAutoEdit::PlayedFocalLength(Cine->LensSettings, FocalLength) != FocalLength)
    {
        // The lens holds a focal length to its own range when set: the path would be planned and proved through a lens
        // the camera never has.
        Error = FString::Printf(TEXT("focalLength %.1f mm is outside the lens of %s, %.1f to %.1f mm: ask for one within it."), FocalLength,
                                Existing ? *FString::Printf(TEXT("'%s'"), *CameraName) : TEXT("a new cine camera"),
                                Cine->LensSettings.MinFocalLength, FMath::Max(Cine->LensSettings.MinFocalLength, Cine->LensSettings.MaxFocalLength));
    }
    if (!Error.IsEmpty())
    {
        Bridge.SendAutomationError(Socket, RequestId, Error, TEXT("INVALID_ARGUMENT"));
        return true;
    }
    if (!bDryRun && !Existing && !McpCoverage::CoverageReplace::MaySpawnCamera(*Request.World))
    {
        Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("No camera '%s' this caller may change: a new one would be spawned into the editor's "
                                                                           "current level, which is outside its paths. Name a camera in a level inside them, or make "
                                                                           "one current. Nothing changed."), *CameraName), TEXT("PATH_NOT_PERMITTED"));
        return true;
    }
    Problem.Side = Problem.ScreenA.X < Problem.ScreenB.X ? 1 : -1; // the one side the screens are seen upright from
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
    for (const double T : SampleTimes(Problem)) // the times the planner judges the camera at, the last included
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
        return Scene.Judge(Location, Rotation, Problem.Lens, Scene.TimeAt(Seconds), Scene.TimeAt(Seconds));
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
    Camera.FocalLength = FocalLength; // set within the flight's undo step, as is its focus
    Camera.FocusOn = Request.A;
    FString Code;
    if (!McpFlyThrough::WriteFlight(Sequence, Camera, KeysOf(Path, Camera.Actor), Result, Code, Error))
    {
        Bridge.SendAutomationError(Socket, RequestId, Error, Code);
        return true;
    }
    // The proof: the camera as the sequence now plays it, over each display frame its cut plays (those audit_camera_path
    // judges), the subjects drifting.
    const TArray<int64> Frames = PlayedFrames(Sequence, *Camera.Actor, Request.World);
    const FCheck Proof = CheckCamera(Scene, Sequence, *Camera.Actor, Frames, Request.Drift);
    // How far the written framing strays from the asked one (keys are toric samples; Sequencer blends between them).
    double Stray = 0.0;
    int64 StrayFrame = Frames.Num() > 0 ? Frames[0] : 0;
    for (const int64 Frame : Frames)
    {
        const FFrameTime Time = FFrameRate::TransformTime(FFrameTime(FFrameNumber(static_cast<int32>(Frame))), Display, Ticks);
        const FTransform View = ViewAt(Sequence, *Camera.Actor, Time);
        const McpFrameShot::FLens Lens = LensAt(Sequence, *Camera.Actor, Time);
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
    // The flight is written either way; pass only when the proof is one (a failing play is fail, a search or clearance
    // model that stopped short is inconclusive).
    FString Why;
    const FString Proved = VerdictOf(Proof, Scene, Why);
    Result->SetObjectField(TEXT("proof"), CheckJson(Proof, Request.Drift, Scene));
    Result->SetStringField(TEXT("verdict"), Proved == TEXT("safe") ? TEXT("pass") : Proved == TEXT("unsafe") ? TEXT("fail") : TEXT("inconclusive"));
    Result->SetNumberField(TEXT("ms"), FMath::RoundToDouble((FPlatformTime::Seconds() - Began) * 1000.0));
    Bridge.SendAutomationResponse(Socket, RequestId, true,
        FString::Printf(TEXT("Flew %s on the %s of the line over %.1f s with no cut, %d keys; checked over %d states (drift %d): %s."), *CameraName,
                        Path.Side > 0 ? TEXT("right") : TEXT("left"), Problem.Seconds, Path.Samples.Num(), Proof.States, Request.Drift,
                        Proved == TEXT("safe") ? TEXT("safe throughout")
                        : Proved == TEXT("unsafe") ? *FString::Printf(TEXT("unsafe at frame %d (%s)"), Proof.Trace.Last().Frame, *Proof.Failure.Kind)
                                                   : *FString::Printf(TEXT("not proved safe (%s)"), *Why)),
        Result);
    return true;
}
} // namespace McpCameraPath
