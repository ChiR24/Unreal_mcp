// Copyright (c) 2025 EngineWire Contributors
//
// audit_sequence's render check (McpSeqAudit.h): a render of the sequence read back. For each camera cut, the rendered
// frame at the middle of the cut is drawn again from every camera the cut track uses, with the sequence's transform
// tracks posed at that frame, and compared by LDR-FLIP. The cut's own camera must give the closest frame of them all,
// and within the threshold: the render shows each cut from the camera the track assigns it, at the place it holds then.

#include "Domains/Sequence/Audit/McpSeqAudit.h"

#include "Camera/CameraComponent.h"
#include "Domains/Inspect/Look/McpLook.h"
#include "Domains/Inspect/Look/McpLookCamera.h"
#include "Domains/Sequence/Cinematics/McpSeqCine.h"
#include "Domains/Sequence/Planner/McpAutoEditPose.h"
#include "Foundation/Image/McpFlip.h"
#include "GameFramework/Actor.h"
#include "HAL/FileManager.h"
#include "LevelSequence.h"
#include "Misc/Paths.h"
#include "MovieScene.h"
#include "MovieSceneTimeHelpers.h"
#include "Sections/MovieSceneCameraCutSection.h"
#include "Tracks/MovieSceneCameraCutTrack.h"

namespace McpSeqAudit
{
namespace
{
AActor* BoundActor(ULevelSequence& Sequence, UWorld* World, const FGuid& Guid)
{
    TArray<UObject*, TInlineAllocator<1>> Found;
    McpSequenceCinematics::LocateBindingObjects(&Sequence, Guid, World, Found);
    return Found.Num() > 0 ? Cast<AActor>(Found[0]) : nullptr;
}

struct FLensView
{
    FTransform Pose;
    double Fov = 90.0;   // horizontal, degrees
    double Aspect = 0.0; // width over height when the camera constrains it, else 0
    TOptional<FPostProcessSettings> PostProcess; // the lens's own (a cine camera's depth of field), drawn as a render draws it
};

// The camera's view at Time: its lens's place on the actor carried to where the sequence has the actor.
FLensView LensViewAt(ULevelSequence& Sequence, AActor& Camera, FFrameTime Time)
{
    FLensView Out;
    const FTransform Pose = McpAutoEdit::PoseAt(McpAutoEdit::TrackOf(Sequence, Camera), Time);
    if (UCameraComponent* Lens = Camera.FindComponentByClass<UCameraComponent>())
    {
        FMinimalViewInfo View;
        Lens->GetCameraView(0.f, View);
        Out.Fov = View.FOV;
        Out.Aspect = View.bConstrainAspectRatio ? View.AspectRatio : 0.0;
        if (View.PostProcessBlendWeight > 0.f)
        {
            Out.PostProcess = View.PostProcessSettings;
        }
        Out.Pose = FTransform(View.Rotation, View.Location).GetRelativeTransform(Camera.GetActorTransform()) * Pose;
        return Out;
    }
    Out.Pose = Pose;
    return Out;
}

// Drawn with each channel's mean and spread moved onto Reference's (Reinhard et al. 2001's colour transfer, in display
// values): a render and an editor capture of one camera differ in exposure and grading (a movie render's eye adaptation
// has its warm-up frames, a capture's snaps on its cut), and which camera drew a frame is a question of what is where in
// it, not of how bright it is.
TArray<FLinearColor> MatchedTo(const TArray<FLinearColor>& Drawn, const TArray<FLinearColor>& Reference)
{
    TArray<FLinearColor> Out = Drawn;
    if (Drawn.Num() == 0 || Drawn.Num() != Reference.Num())
    {
        return Out;
    }
    for (int32 Channel = 0; Channel < 3; ++Channel)
    {
        const auto Moments = [Channel](const TArray<FLinearColor>& Pixels, double& OutMean, double& OutSpread) {
            double Sum = 0.0, Squares = 0.0;
            for (const FLinearColor& C : Pixels)
            {
                const double V = C.Component(Channel);
                Sum += V;
                Squares += V * V;
            }
            OutMean = Sum / Pixels.Num();
            OutSpread = FMath::Sqrt(FMath::Max(0.0, Squares / Pixels.Num() - OutMean * OutMean));
        };
        double DrawnMean, DrawnSpread, RefMean, RefSpread;
        Moments(Drawn, DrawnMean, DrawnSpread);
        Moments(Reference, RefMean, RefSpread);
        const double Gain = DrawnSpread > 1e-6 ? RefSpread / DrawnSpread : 1.0;
        for (FLinearColor& C : Out)
        {
            C.Component(Channel) = static_cast<float>(FMath::Clamp((C.Component(Channel) - DrawnMean) * Gain + RefMean, 0.0, 1.0));
        }
    }
    return Out;
}

// The rendered frames in Folder by frame number: the last run of digits in each file's name.
TMap<int64, FString> FramesIn(const FString& Folder)
{
    TArray<FString> Files;
    IFileManager::Get().FindFilesRecursive(Files, *Folder, TEXT("*.*"), true, false);
    Files.Sort();
    TMap<int64, FString> Out;
    for (const FString& File : Files)
    {
        const FString Ext = FPaths::GetExtension(File).ToLower();
        if (Ext != TEXT("png") && Ext != TEXT("bmp") && Ext != TEXT("jpg") && Ext != TEXT("jpeg"))
        {
            continue;
        }
        const FString Base = FPaths::GetBaseFilename(File);
        int32 End = Base.Len();
        while (End > 0 && !FChar::IsDigit(Base[End - 1]))
        {
            --End;
        }
        int32 Start = End;
        while (Start > 0 && FChar::IsDigit(Base[Start - 1]))
        {
            --Start;
        }
        if (Start < End)
        {
            const int64 Frame = FCString::Atoi64(*Base.Mid(Start, End - Start));
            // A lossless frame over a JPEG one when both were written.
            if (!Out.Contains(Frame) || Ext == TEXT("png"))
            {
                Out.Add(Frame, File);
            }
        }
    }
    return Out;
}

// The sequence's transform tracks posed at Time on every bound actor, put back when it goes.
class FPosedAt
{
public:
    FPosedAt(ULevelSequence& Sequence, UWorld* World, FFrameTime Time)
    {
        for (const FMovieSceneBinding& Binding : AsConst(*Sequence.GetMovieScene()).GetBindings())
        {
            AActor* Actor = BoundActor(Sequence, World, Binding.GetObjectGuid());
            const McpAutoEdit::FPoseTrack Track = Actor ? McpAutoEdit::TrackOf(Sequence, *Actor) : McpAutoEdit::FPoseTrack();
            if (Actor && Track.Sections.Num() > 0 && !Saved.Contains(Actor))
            {
                Saved.Add(Actor, Actor->GetActorTransform());
                Actor->SetActorTransform(McpAutoEdit::PoseAt(Track, Time), false, nullptr, ETeleportType::TeleportPhysics);
            }
        }
    }
    ~FPosedAt()
    {
        for (const TPair<TWeakObjectPtr<AActor>, FTransform>& Pair : Saved)
        {
            if (AActor* Actor = Pair.Key.Get())
            {
                Actor->SetActorTransform(Pair.Value, false, nullptr, ETeleportType::TeleportPhysics);
            }
        }
    }

private:
    TMap<TWeakObjectPtr<AActor>, FTransform> Saved;
};
} // namespace

bool ResolveFramesDir(const FString& Given, FString& OutDir, FString& OutError)
{
    FString ProjectDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
    FPaths::NormalizeDirectoryName(ProjectDir);
    FString Dir = Given.Replace(TEXT("{project_dir}"), *ProjectDir, ESearchCase::IgnoreCase);
    Dir = FPaths::IsRelative(Dir) ? FPaths::Combine(ProjectDir, Dir) : Dir;
    Dir = FPaths::ConvertRelativePathToFull(Dir);
    FPaths::NormalizeDirectoryName(Dir);
    FPaths::CollapseRelativeDirectories(Dir);
    if (!FPaths::IsUnderDirectory(Dir, ProjectDir))
    {
        OutError = FString::Printf(TEXT("framesDir '%s' is outside the project."), *Given);
        return false;
    }
    if (!IFileManager::Get().DirectoryExists(*Dir))
    {
        OutError = FString::Printf(TEXT("framesDir '%s' does not exist."), *Given);
        return false;
    }
    OutDir = Dir;
    return true;
}

void ReadRender(ULevelSequence& Sequence, UWorld* World, const FString& FramesDir, double Threshold,
                TArray<FFinding>& OutFindings, TArray<TSharedPtr<FJsonValue>>& OutRows)
{
    UMovieScene* Scene = Sequence.GetMovieScene();
    const UMovieSceneCameraCutTrack* Track = Scene ? Cast<UMovieSceneCameraCutTrack>(Scene->GetCameraCutTrack()) : nullptr;
    if (!Track || !World)
    {
        return;
    }
    struct FCutRange
    {
        AActor* Camera = nullptr;
        FString Label;
        int64 First = 0; // display frames, [First, End)
        int64 End = 0;
    };
    const FFrameRate Ticks = Scene->GetTickResolution();
    const FFrameRate Display = Scene->GetDisplayRate();
    const TRange<FFrameNumber> Playback = Scene->GetPlaybackRange();
    const auto ToDisplay = [&](FFrameNumber At) { return FFrameRate::TransformTime(FFrameTime(At), Ticks, Display).RoundToFrame().Value; };
    TArray<FCutRange> Cuts;
    TArray<AActor*> Cameras;
    for (const UMovieSceneSection* Section : Track->GetAllSections())
    {
        const UMovieSceneCameraCutSection* Cut = Cast<UMovieSceneCameraCutSection>(Section);
        if (!Cut || !Cut->IsActive())
        {
            continue;
        }
        const TRange<FFrameNumber> Range = TRange<FFrameNumber>::Intersection(Cut->GetRange(), Playback);
        if (Range.IsEmpty() || !Range.HasLowerBound() || !Range.HasUpperBound())
        {
            continue;
        }
        FCutRange& Row = Cuts.AddDefaulted_GetRef();
        Row.Camera = BoundActor(Sequence, World, Cut->GetCameraBindingID().GetGuid());
        Row.Label = Row.Camera ? Row.Camera->GetActorLabel() : FString(TEXT("(unbound)"));
        Row.First = ToDisplay(UE::MovieScene::DiscreteInclusiveLower(Range));
        Row.End = ToDisplay(UE::MovieScene::DiscreteExclusiveUpper(Range));
        if (Row.Camera)
        {
            Cameras.AddUnique(Row.Camera);
        }
    }
    Cuts.Sort([](const FCutRange& A, const FCutRange& B) { return A.First < B.First; });
    const TMap<int64, FString> Frames = FramesIn(FramesDir);
    for (int32 Index = 0; Index < Cuts.Num(); ++Index)
    {
        const FCutRange& Cut = Cuts[Index];
        const FString Subject = FString::Printf(TEXT("cut %d, frames %lld-%lld (%s)"), Index + 1, Cut.First, Cut.End - 1, *Cut.Label);
        // Three rendered frames across the cut (nearest its quarters), so one frame a renderer drew wrong (a flash, a
        // frame drawn before its shaders) is told from a cut that reads wrong throughout.
        TArray<int64> Picked;
        for (const int64 Quarter : {Cut.First + (Cut.End - Cut.First) / 4, (Cut.First + Cut.End - 1) / 2, Cut.First + 3 * (Cut.End - Cut.First) / 4})
        {
            for (int64 Step = 0; Step <= Cut.End - Cut.First; ++Step)
            {
                const int64* Hit = nullptr;
                for (const int64 Candidate : {Quarter - Step, Quarter + Step})
                {
                    if (!Hit && Candidate >= Cut.First && Candidate < Cut.End && Frames.Contains(Candidate) && !Picked.Contains(Candidate))
                    {
                        Picked.Add(Candidate);
                        Hit = &Picked.Last();
                    }
                }
                if (Hit)
                {
                    break;
                }
            }
        }
        Picked.Sort();
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetNumberField(TEXT("cut"), Index + 1);
        Row->SetNumberField(TEXT("firstFrame"), static_cast<double>(Cut.First));
        Row->SetNumberField(TEXT("endFrame"), static_cast<double>(Cut.End));
        Row->SetStringField(TEXT("camera"), Cut.Label);
        OutRows.Add(MakeShared<FJsonValueObject>(Row));
        if (!Cut.Camera)
        {
            OutFindings.Add({TEXT("render"), TEXT("render_unbound_camera"), Subject, TEXT("the cut's camera binding finds no camera in the open level, so its render cannot be read back")});
            Row->SetBoolField(TEXT("matched"), false);
            continue;
        }
        if (Picked.Num() == 0)
        {
            OutFindings.Add({TEXT("render"), TEXT("render_missing"), Subject, FString::Printf(TEXT("no rendered frame of this cut in %s"), *FramesDir)});
            Row->SetBoolField(TEXT("matched"), false);
            continue;
        }
        struct FJudged
        {
            int64 Frame = 0;
            double Own = -1.0, BestOther = TNumericLimits<double>::Max();
            FString BestOtherLabel, Why, File, Expected;
            TArray<TSharedPtr<FJsonValue>> Scores;
        };
        TArray<FJudged> Judged;
        for (const int64 Frame : Picked)
        {
            FJudged& J = Judged.AddDefaulted_GetRef();
            J.Frame = Frame;
            J.File = FPaths::GetCleanFilename(Frames[Frame]);
            TArray<FLinearColor> Rendered;
            FIntPoint Size;
            bool bFloat = false;
            FString Error;
            if (!McpLook::ReadImage(Frames[Frame], Rendered, Size, bFloat, Error))
            {
                J.Why = Error;
                continue;
            }
            const FFrameTime At = FFrameRate::TransformTime(FFrameTime(FFrameNumber(static_cast<int32>(Frame))), Display, Ticks);
            const FPosedAt Posed(Sequence, World, At);
            for (AActor* Camera : Cameras)
            {
                const FLensView View = LensViewAt(Sequence, *Camera, At);
                const double RenderAspect = double(Size.X) / FMath::Max(1, Size.Y);
                if (Camera == Cut.Camera && View.Aspect > 0.0 && FMath::Abs(View.Aspect - RenderAspect) > 0.01)
                {
                    J.Why = FString::Printf(TEXT("the camera constrains its frame to %.3f and the render is %.3f, so the render is letterboxed"), View.Aspect, RenderAspect);
                }
                McpLook::FCameraOptions Options;
                Options.bTemporal = false;
                Options.PostProcess = View.PostProcess;
                McpLook::FFrameCamera Capture(*World, View.Pose.GetLocation(), View.Pose.Rotator(), static_cast<float>(View.Fov), Size, Options);
                TArray<FLinearColor> Drawn = Capture.Draw(SCS_FinalColorLDR, 8);
                if (Drawn.Num() == 0 || Capture.Size() != Size)
                {
                    J.Why = Drawn.Num() == 0 ? FString(TEXT("this editor cannot render a capture"))
                                             : FString::Printf(TEXT("the render is %dx%d, which a capture cannot match (whole steps of 8)"), Size.X, Size.Y);
                    break;
                }
                McpFlip::FResult Flip;
                FString FlipError;
                Drawn = MatchedTo(Drawn, Rendered);
                if (!McpFlip::Ldr(Rendered, Drawn, Size, McpFlip::PixelsPerDegreeFromFov(Size.X, View.Fov), Flip, FlipError))
                {
                    J.Why = FlipError;
                    break;
                }
                const double Mean = Flip.Stats.Mean;
                TSharedPtr<FJsonObject> Score = MakeShared<FJsonObject>();
                Score->SetStringField(TEXT("camera"), Camera->GetActorLabel());
                Score->SetNumberField(TEXT("flip"), FMath::RoundToDouble(Mean * 10000.0) / 10000.0);
                J.Scores.Add(MakeShared<FJsonValueObject>(Score));
                if (Camera == Cut.Camera)
                {
                    J.Own = Mean;
                    // What the cut's camera draws in the editor now, as compared, for a person to set beside the render.
                    FString WriteError;
                    const FString Stem = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("EngineWire/RenderReadback") /
                        FString::Printf(TEXT("%s_%04lld_expected"), *Sequence.GetName(), static_cast<long long>(Frame)));
                    McpLook::WriteCapture(Stem, Drawn, Size, McpLook::ESource::Ldr, J.Expected, WriteError);
                }
                else if (Mean < J.BestOther)
                {
                    J.BestOther = Mean;
                    J.BestOtherLabel = Camera->GetActorLabel();
                }
            }
        }
        // The cut reads as its median frame; a frame apart from it is a glitch of that frame, noted.
        TArray<int32> Order;
        for (int32 I = 0; I < Judged.Num(); ++I)
        {
            Order.Add(I);
        }
        Order.Sort([&Judged](int32 L, int32 R) {
            const double A = Judged[L].Own < 0.0 ? TNumericLimits<double>::Max() : Judged[L].Own;
            const double B = Judged[R].Own < 0.0 ? TNumericLimits<double>::Max() : Judged[R].Own;
            return A < B;
        });
        const FJudged& Median = Judged[Order[(Order.Num() - 1) / 2]];
        TArray<TSharedPtr<FJsonValue>> FrameRows;
        for (const FJudged& J : Judged)
        {
            TSharedPtr<FJsonObject> FrameRow = MakeShared<FJsonObject>();
            // Kept small: the cut row carries the median frame's file, captures and every camera's score.
            FrameRow->SetNumberField(TEXT("frame"), static_cast<double>(J.Frame));
            if (J.Own >= 0.0)
            {
                FrameRow->SetNumberField(TEXT("flip"), FMath::RoundToDouble(J.Own * 10000.0) / 10000.0);
            }
            if (!J.BestOtherLabel.IsEmpty())
            {
                FrameRow->SetNumberField(TEXT("nearestOtherFlip"), FMath::RoundToDouble(J.BestOther * 10000.0) / 10000.0);
            }
            FrameRows.Add(MakeShared<FJsonValueObject>(FrameRow));
        }
        Row->SetArrayField(TEXT("frames"), FrameRows);
        Row->SetNumberField(TEXT("frame"), static_cast<double>(Median.Frame));
        Row->SetStringField(TEXT("file"), Median.File);
        Row->SetArrayField(TEXT("cameras"), Median.Scores);
        if (!Median.Expected.IsEmpty())
        {
            Row->SetStringField(TEXT("expected"), Median.Expected);
        }
        const double Own = Median.Own, BestOther = Median.BestOther;
        const FString& BestOtherLabel = Median.BestOtherLabel;
        const FString& Why = Median.Why;
        const int64 Frame = Median.Frame;
        if (Own < 0.0)
        {
            OutFindings.Add({TEXT("render"), Why.Contains(TEXT("letterboxed")) ? TEXT("render_letterboxed") : TEXT("render_not_compared"), Subject, Why});
            Row->SetBoolField(TEXT("matched"), false);
            continue;
        }
        Row->SetNumberField(TEXT("flip"), FMath::RoundToDouble(Own * 10000.0) / 10000.0);
        const bool bClosest = BestOtherLabel.IsEmpty() || Own < BestOther;
        const bool bMatched = bClosest && Own <= Threshold && Why.IsEmpty();
        Row->SetBoolField(TEXT("matched"), bMatched);
        if (!BestOtherLabel.IsEmpty())
        {
            Row->SetStringField(TEXT("nearestOtherCamera"), BestOtherLabel);
            Row->SetNumberField(TEXT("nearestOtherFlip"), FMath::RoundToDouble(BestOther * 10000.0) / 10000.0);
        }
        if (!Why.IsEmpty())
        {
            OutFindings.Add({TEXT("render"), TEXT("render_letterboxed"), Subject, Why});
        }
        else if (!bClosest)
        {
            OutFindings.Add({TEXT("render"), TEXT("render_wrong_camera"), Subject,
                             FString::Printf(TEXT("frame %lld reads as %s (FLIP %.3f), not its own camera %s (FLIP %.3f)"), Frame, *BestOtherLabel, BestOther, *Cut.Label, Own)});
        }
        else if (Own > Threshold)
        {
            OutFindings.Add({TEXT("render"), TEXT("render_differs"), Subject,
                             FString::Printf(TEXT("frame %lld against its camera %s: FLIP %.3f, over %.3f"), Frame, *Cut.Label, Own, Threshold)});
        }
        if (bMatched)
        {
            for (const FJudged& J : Judged)
            {
                if (J.Own > Threshold || (!J.BestOtherLabel.IsEmpty() && J.Own >= J.BestOther))
                {
                    OutFindings.Add({TEXT("render"), TEXT("render_frame_glitch"), Subject,
                                     FString::Printf(TEXT("frame %lld alone reads apart from its camera (FLIP %.3f; the cut's other frames match): a frame the "
                                                          "renderer drew wrong"), J.Frame, J.Own),
                                     false});
                }
            }
        }
    }
}
} // namespace McpSeqAudit
