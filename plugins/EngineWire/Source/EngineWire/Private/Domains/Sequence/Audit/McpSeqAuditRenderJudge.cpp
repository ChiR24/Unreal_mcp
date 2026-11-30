// Copyright (c) 2025 EngineWire Contributors
//
// audit_sequence's render readback (McpSeqAuditReadback.h): the cut track's cuts in display frames, the rendered frames
// picked across each, and one frame judged: drawn again from every camera and compared by LDR-FLIP.

#include "Domains/Sequence/Audit/McpSeqAuditReadback.h"

#include "Domains/Inspect/Look/McpLook.h"
#include "Domains/Inspect/Look/McpLookCamera.h"
#include "Foundation/Image/McpFlip.h"
#include "GameFramework/Actor.h"
#include "LevelSequence.h"
#include "Misc/Paths.h"
#include "MovieScene.h"
#include "MovieSceneTimeHelpers.h"
#include "Sections/MovieSceneCameraCutSection.h"
#include "Tracks/MovieSceneCameraCutTrack.h"

namespace McpSeqAudit::Readback
{
TArray<FCutRange> CutsOf(ULevelSequence& Sequence, UWorld& World, TArray<AActor*>& OutCameras)
{
    TArray<FCutRange> Cuts;
    UMovieScene* Scene = Sequence.GetMovieScene();
    const UMovieSceneCameraCutTrack* Track = Scene ? Cast<UMovieSceneCameraCutTrack>(Scene->GetCameraCutTrack()) : nullptr;
    if (!Track)
    {
        return Cuts;
    }
    const FFrameRate Ticks = Scene->GetTickResolution();
    const FFrameRate Display = Scene->GetDisplayRate();
    const TRange<FFrameNumber> Playback = Scene->GetPlaybackRange();
    const auto ToDisplay = [&](FFrameNumber At) { return FFrameRate::TransformTime(FFrameTime(At), Ticks, Display).RoundToFrame().Value; };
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
    FString Error;
    if (!McpLook::ReadImage(File, Rendered, Size, bFloat, Error))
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
    return J;
}
} // namespace McpSeqAudit::Readback
