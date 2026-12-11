// Copyright (c) 2025 EngineWire Contributors
//
// compile_camera_path and audit_camera_path's proof (McpCameraPathRequest.h): the display frames a camera is cut to, the
// model check of the camera over them with the subjects' timing drifting, and its verdict and JSON.
#include "Domains/Sequence/CameraPath/McpCameraPathRequest.h"

#include "Domains/Sequence/Cinematics/McpSeqCine.h"
#include "Domains/Sequence/Planner/McpAutoEditPose.h"
#include "GameFramework/Actor.h"
#include "LevelSequence.h"
#include "MovieScene.h"
#include "MovieSceneTimeHelpers.h"
#include "Sections/MovieSceneCameraCutSection.h"
#include "Tracks/MovieSceneCameraCutTrack.h"

namespace McpCameraPath::Request
{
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

TArray<int64> PlayedFrames(ULevelSequence& Sequence, AActor& Camera, UWorld* World)
{
    const UMovieScene* Movie = Sequence.GetMovieScene();
    const FFrameRate Ticks = Movie->GetTickResolution(), Display = Movie->GetDisplayRate();
    TArray<TRange<FFrameNumber>> Ranges;
    const FGuid Binding = McpSequenceCinematics::FindExistingBinding(&Sequence, &Camera, World);
    if (const UMovieSceneCameraCutTrack* Cuts = Cast<UMovieSceneCameraCutTrack>(Movie->GetCameraCutTrack()))
    {
        for (const UMovieSceneSection* Section : Cuts->GetAllSections())
        {
            const UMovieSceneCameraCutSection* Cut = Cast<UMovieSceneCameraCutSection>(Section);
            if (Cut && Cut->IsActive() && Binding.IsValid() && Cut->GetCameraBindingID().GetGuid() == Binding)
            {
                Ranges.Add(TRange<FFrameNumber>::Intersection(Cut->GetRange(), Movie->GetPlaybackRange()));
            }
        }
    }
    if (Ranges.IsEmpty())
    {
        Ranges.Add(Movie->GetPlaybackRange());
    }
    TSet<int64> Played;
    for (const TRange<FFrameNumber>& Range : Ranges)
    {
        if (Range.IsEmpty() || !Range.HasLowerBound() || !Range.HasUpperBound())
        {
            continue;
        }
        const int64 To = McpAutoEdit::ShownFrom(UE::MovieScene::DiscreteExclusiveUpper(Range), Ticks, Display);
        for (int64 Frame = McpAutoEdit::ShownFrom(UE::MovieScene::DiscreteInclusiveLower(Range), Ticks, Display); Frame < To; ++Frame)
        {
            Played.Add(Frame);
        }
    }
    TArray<int64> Frames = Played.Array();
    Frames.Sort();
    return Frames;
}

FCheck CheckCamera(const FScene& Scene, ULevelSequence& Sequence, AActor& Camera, const TArray<int64>& Frames, int32 Drift)
{
    const UMovieScene* Movie = Sequence.GetMovieScene();
    const FFrameRate Ticks = Movie->GetTickResolution(), Display = Movie->GetDisplayRate();
    const auto TimeOf = [&](int64 Frame) { return FFrameRate::TransformTime(FFrameTime(FFrameNumber(static_cast<int32>(Frame))), Display, Ticks); };
    FCheckModel Model;
    Model.Frames = Frames.Num();
    Model.Drift = Drift;
    for (int32 Index = 1; Index < Frames.Num(); ++Index) // a gap between cuts still plays: the drift moves on through it
    {
        Model.Steps.Add(static_cast<int32>(FMath::Min<int64>(Frames[Index] - Frames[Index - 1], 2 * MaxDrift + 1)));
    }
    const int64 First = Frames.Num() > 0 ? Frames[0] : 0, Last = Frames.Num() > 0 ? Frames.Last() : 0;
    // The camera, its lens and what else the sequence moves as it plays them at the frame; the subjects Drift frames off,
    // within the frames.
    Model.Judge = [&, First, Last](int32 Index, int32 DriftNow) {
        const FFrameTime Time = TimeOf(Frames[Index]);
        const FTransform View = ViewAt(Sequence, Camera, Time);
        const int64 SubjectFrame = FMath::Clamp<int64>(Frames[Index] + DriftNow, First, Last);
        return Scene.Judge(View.GetLocation(), View.GetRotation(), LensAt(Sequence, Camera, Time), TimeOf(SubjectFrame), Time);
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
    if (Checked.Trace.Num() > 0)
    {
        return TEXT("unsafe"); // a failing play stands, whatever the search or the clearance model left out
    }
    OutWhy = !Checked.Error.IsEmpty() ? Checked.Error
             : !Checked.bExhausted ? FString::Printf(TEXT("the search stopped at its limit of %d states before every frame and drift was reached"), Checked.States)
                                   : Scene.Unmeasured();
    return OutWhy.IsEmpty() ? TEXT("safe") : TEXT("inconclusive");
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
} // namespace McpCameraPath::Request
