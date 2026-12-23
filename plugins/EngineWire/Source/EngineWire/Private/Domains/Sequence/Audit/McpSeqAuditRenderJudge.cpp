// Copyright (c) 2025 EngineWire Contributors
//
// audit_sequence's render readback (McpSeqAuditReadback.h): the cut track's cuts in display frames, the rendered frames
// picked across each, and one frame judged: drawn again from every camera, each at the exposure that best explains the
// render, and compared by LDR-FLIP.

#include "Domains/Sequence/Audit/McpSeqAuditReadback.h"

#include "Domains/Inspect/Look/McpLook.h"
#include "Domains/Inspect/Look/McpLookCamera.h"
#include "Domains/Sequence/Cinematics/McpSeqCine.h"
#include "Domains/Sequence/Planner/McpAutoEditPose.h"
#include "Foundation/Image/McpFlip.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Interfaces/Interface_PostProcessVolume.h"
#include "LevelSequence.h"
#include "Misc/Paths.h"
#include "MovieScene.h"
#include "MovieSceneTimeHelpers.h"
#include "Sections/MovieSceneCameraCutSection.h"
#include "Tracks/MovieSceneCameraCutTrack.h"
#include "UObject/Package.h"

namespace McpSeqAudit::Readback
{
TArray<FCutRange> CutsOf(ULevelSequence& Sequence, UWorld& World, TArray<AActor*>& OutCameras)
{
    TArray<FCutRange> Cuts;
    UMovieScene* Scene = Sequence.GetMovieScene();
    const UMovieSceneCameraCutTrack* Track = Scene ? McpSequenceCinematics::CameraCutTrack(*Scene) : nullptr;
    if (!Track)
    {
        return Cuts;
    }
    const FFrameRate Ticks = Scene->GetTickResolution();
    const FFrameRate Display = Scene->GetDisplayRate();
    const TRange<FFrameNumber> Playback = Scene->GetPlaybackRange();
    const auto ToDisplay = [&](FFrameNumber At) { return McpAutoEdit::ShownFrom(At, Ticks, Display); }; // a cut plays from its first whole frame to the next's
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
        Row.Camera = BoundActor(Sequence, &World, Cut->GetCameraBindingID().GetGuid());
        Row.Label = Row.Camera ? Row.Camera->GetActorLabel() : FString(TEXT("(unbound)"));
        Row.First = ToDisplay(UE::MovieScene::DiscreteInclusiveLower(Range));
        Row.End = ToDisplay(UE::MovieScene::DiscreteExclusiveUpper(Range));
        if (Row.Camera)
        {
            OutCameras.AddUnique(Row.Camera);
        }
    }
    Cuts.Sort([](const FCutRange& A, const FCutRange& B) { return A.First < B.First; });
    return Cuts;
}

// Three rendered frames across the cut (nearest its quarters), so one frame a renderer drew wrong (a flash, a frame drawn
// before its shaders) is told from a cut that reads wrong throughout.
TArray<int64> PickFrames(const FCutRange& Cut, const TMap<int64, FString>& Frames)
{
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
    return Picked;
}

namespace
{
// The exposure compensation a camera draws at where it stands, as the engine blends it for a view: the project's default
// (r.DefaultFeature.AutoExposure.Bias, which every view starts from), then the level's post-process volumes in ascending
// priority (an unbound one at its blend weight, a bound one fading out over its blend radius from its edge), then the
// lens's own on top. The capture's walk sets the compensation outright, so it starts here or it throws a volume's away
// (a lighting mood's manual exposure holds a sunny courtyard at -12.5 stops).
float ViewBias(UWorld& World, const FVector& At, const TOptional<FPostProcessSettings>& Post)
{
    const IConsoleVariable* Default = IConsoleManager::Get().FindConsoleVariable(TEXT("r.DefaultFeature.AutoExposure.Bias"));
    float Bias = Default ? Default->GetFloat() : 0.f;
    const auto Blend = [&](IInterface_PostProcessVolume& Volume) {
        const FPostProcessVolumeProperties Properties = Volume.GetProperties();
        if (!Properties.bIsEnabled || !Properties.Settings || !Properties.Settings->bOverride_AutoExposureBias)
        {
            return;
        }
        float Weight = FMath::Clamp(Properties.BlendWeight, 0.f, 1.f);
        if (!Properties.bIsUnbound)
        {
            float Distance = 0.f;
            Volume.EncompassesPoint(At, 0.f, &Distance);
            Weight = Distance < 0.f || Distance > Properties.BlendRadius ? 0.f
                   : Properties.BlendRadius >= 1.f                     ? Weight * (1.f - Distance / Properties.BlendRadius)
                                                                       : Weight;
        }
        Bias = FMath::Lerp(Bias, Properties.Settings->AutoExposureBias, Weight);
    };
#if MCP_HAS_POST_PROCESS_VOLUME_ITERATOR
    for (IInterface_PostProcessVolume& Volume : World.GetPostProcessVolumeIterator())
    {
        Blend(Volume);
    }
#else
    for (IInterface_PostProcessVolume* Volume : World.PostProcessVolumes)
    {
        if (Volume)
        {
            Blend(*Volume);
        }
    }
#endif
    if (Post.IsSet() && Post->bOverride_AutoExposureBias)
    {
        Bias = Post->AutoExposureBias; // the frame camera draws the lens's settings at full weight
    }
    return Bias;
}

struct FFit
{
    TArray<FLinearColor> Drawn; // colour-matched to the render, as compared
    double Mean = TNumericLimits<double>::Max();
    double Stops = 0.0; // over the compensation the camera draws at where it stands (ViewBias)
    FString Why;
};

// The camera's frame at the exposure that best explains the render, by mean LDR-FLIP. A movie render's auto exposure and
// an editor capture's meter one view to exposures a stop and more apart (measured on a close shot: the render brighter,
// its own camera at 0.21 against it, 0.08 with both exposures held), and an exposure seen through the tone curve is no
// colour transfer's shift and scale. The compensation is walked from the one it draws at in whole stops while the FLIP
// falls (to four stops either way), then the parabola through the best stop and its neighbours gives the last draw.
FFit FitExposure(McpLook::FFrameCamera& Capture, float Base, const TArray<FLinearColor>& Rendered, const FIntPoint& Size, double PixelsPerDegree)
{
    FFit Best;
    TMap<int32, double> Tried; // by quarter stops
    const auto Try = [&](double Stops) -> double {
        const int32 Key = FMath::RoundToInt(Stops * 4.0);
        if (const double* Seen = Tried.Find(Key))
        {
            return *Seen;
        }
        Capture.SetExposureBias(Base + Key / 4.f);
        TArray<FLinearColor> Drawn = Capture.Draw(SCS_FinalColorLDR, 4);
        double Mean = TNumericLimits<double>::Max();
        McpFlip::FResult Flip;
        FString Why;
        if (Drawn.Num() != Size.X * Size.Y)
        {
            Why = Drawn.Num() == 0 ? Capture.NotDrawnWhy() : FString::Printf(TEXT("the render is %dx%d, which a capture cannot match (whole steps of 8)"), Size.X, Size.Y);
        }
        else
        {
            Drawn = MatchedTo(Drawn, Rendered);
            Mean = McpFlip::Ldr(Rendered, Drawn, Size, PixelsPerDegree, Flip, Why) ? Flip.Stats.Mean : Mean;
        }
        Tried.Add(Key, Mean);
        if (Mean < Best.Mean)
        {
            Best.Drawn = MoveTemp(Drawn), Best.Mean = Mean, Best.Stops = Key / 4.0;
        }
        else if (Best.Drawn.Num() == 0)
        {
            Best.Why = Why;
        }
        return Mean;
    };
    double At = 0.0, Here = Try(0.0);
    if (Best.Drawn.Num() == 0)
    {
        return Best;
    }
    const double Step = Try(1.0) < Try(-1.0) ? 1.0 : -1.0;
    while (FMath::Abs(At + Step) <= 4.0 && Try(At + Step) < Here)
    {
        At += Step, Here = Try(At);
    }
    const double Left = Try(At - 1.0), Right = Try(At + 1.0), Curve = Left - 2.0 * Here + Right;
    if (Curve > 1e-9 && Left < TNumericLimits<double>::Max() && Right < TNumericLimits<double>::Max())
    {
        Try(At + FMath::Clamp(0.5 * (Left - Right) / Curve, -0.5, 0.5));
    }
    return Best;
}
} // namespace

FJudged JudgeFrame(ULevelSequence& Sequence, UWorld& World, const FCutRange& Cut, const TArray<AActor*>& Cameras, int64 Frame, const FString& File)
{
    const UMovieScene* Scene = Sequence.GetMovieScene();
    const FFrameRate Ticks = Scene->GetTickResolution();
    const FFrameRate Display = Scene->GetDisplayRate();
    FJudged J;
    J.Frame = Frame;
    J.File = FPaths::GetCleanFilename(File);
    TArray<FLinearColor> Rendered;
    FIntPoint Size;
    bool bFloat = false;
    FString Code, Error;
    if (!McpLook::ReadImage(File, Rendered, Size, bFloat, Code, Error))
    {
        J.Why = Error;
        return J;
    }
    const FFrameTime At = FFrameRate::TransformTime(FFrameTime(FFrameNumber(static_cast<int32>(Frame))), Display, Ticks);
    const FPosedAt Posed(Sequence, &World, At);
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
        McpLook::FFrameCamera Capture(World, View.Pose.GetLocation(), View.Pose.Rotator(), static_cast<float>(View.Fov), Size, Options);
        FFit Fit = FitExposure(Capture, ViewBias(World, View.Pose.GetLocation(), View.PostProcess), Rendered, Size, McpFlip::PixelsPerDegreeFromFov(Size.X, View.Fov));
        if (Fit.Drawn.Num() == 0)
        {
            J.Why = Fit.Why;
            break;
        }
        const TArray<FLinearColor>& Drawn = Fit.Drawn;
        const double Mean = Fit.Mean;
        TSharedPtr<FJsonObject> Score = MakeShared<FJsonObject>();
        Score->SetStringField(TEXT("camera"), Camera->GetActorLabel());
        Score->SetNumberField(TEXT("flip"), FMath::RoundToDouble(Mean * 10000.0) / 10000.0);
        Score->SetNumberField(TEXT("exposureStops"), Fit.Stops);
        J.Scores.Add(MakeShared<FJsonValueObject>(Score));
        if (Camera == Cut.Camera)
        {
            J.Own = Mean;
            // What the cut's camera draws in the editor now, as compared, for a person to set beside the render: under the
            // sequence's package path, so two sequences of one name in different folders never write over each other's.
            FString WriteError;
            const FString Stem = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("EngineWire/RenderReadback") /
                FString::Printf(TEXT("%s_%04lld_expected"), *Sequence.GetOutermost()->GetName().Mid(1), static_cast<int64>(Frame)));
            McpLook::WriteCapture(Stem, Drawn, Size, McpLook::ESource::Ldr, J.Expected, WriteError);
        }
        else if (Mean < J.BestOther)
        {
            J.BestOther = Mean;
            J.BestOtherLabel = Camera->GetActorLabel();
        }
    }
    return J;
}
} // namespace McpSeqAudit::Readback
