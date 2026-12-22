// Copyright (c) 2025 EngineWire Contributors
//
// audit_sequence's render readback helpers (McpSeqAuditReadback.h): the cameras' lenses and the sequence's poses at a
// frame, the rendered frames on disk, and the colour transfer that sets a capture beside a render.

#include "Domains/Sequence/Audit/McpSeqAuditReadback.h"
#include "Domains/Sequence/Audit/McpSeqAudit.h"

#include "Camera/CameraComponent.h"
#include "CineCameraComponent.h"
#include "Components/SceneComponent.h"
#include "Domains/Sequence/Cinematics/McpSeqCine.h"
#include "Domains/Sequence/Planner/McpAutoEditPose.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPaths.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "GameFramework/Actor.h"
#include "HAL/FileManager.h"
#include "LevelSequence.h"
#include "Misc/Paths.h"
#include "MovieScene.h"

namespace McpSeqAudit::Readback
{
AActor* BoundActor(ULevelSequence& Sequence, UWorld* World, const FGuid& Guid)
{
    TArray<UObject*, TInlineAllocator<1>> Found;
    McpSequenceCinematics::LocateBindingObjects(&Sequence, Guid, World, Found);
    return Found.Num() > 0 ? Cast<AActor>(Found[0]) : nullptr;
}

namespace
{
// The lens's horizontal field of view at Time: as the sequence keys it there (a cine camera's focal length, any other
// camera's field of view), else Now. A cine camera's is its filmback (cropped, desqueezed) over its focal length, so a
// keyed length, held to the lens's range as playback holds it (one of zero or less plays the shortest), scales the
// tangent of its half angle.
double FovAt(ULevelSequence& Sequence, AActor& Camera, const UCameraComponent& Lens, FFrameTime Time, double Now)
{
    double Keyed = 0.0;
    if (const UCineCameraComponent* Cine = Cast<UCineCameraComponent>(&Lens))
    {
        const bool bKeyed = McpAutoEdit::KeyedFloatAt(Sequence, Camera, GET_MEMBER_NAME_CHECKED(UCineCameraComponent, CurrentFocalLength), Time, Keyed);
        const double Played = bKeyed ? McpAutoEdit::PlayedFocalLength(Cine->LensSettings, Keyed) : 0.0;
        const double HalfNow = FMath::DegreesToRadians(static_cast<double>(Cine->GetHorizontalFieldOfView())) / 2.0;
        return Played > 0.0 ? FMath::RadiansToDegrees(2.0 * FMath::Atan(FMath::Tan(HalfNow) * Cine->CurrentFocalLength / Played)) : Now;
    }
    return McpAutoEdit::KeyedFloatAt(Sequence, Camera, GET_MEMBER_NAME_CHECKED(UCameraComponent, FieldOfView), Time, Keyed) && Keyed > 0.0 ? Keyed : Now;
}

// The bound actors the sequence's transform tracks move, each with its track, all read before any of them is moved.
TArray<McpAutoEdit::FPoseTrack> PosedTracks(ULevelSequence& Sequence, UWorld* World)
{
    TArray<McpAutoEdit::FPoseTrack> Out;
    for (const FMovieSceneBinding& Binding : AsConst(*Sequence.GetMovieScene()).GetBindings())
    {
        AActor* Actor = BoundActor(Sequence, World, Binding.GetObjectGuid());
        McpAutoEdit::FPoseTrack Track = Actor && Actor->GetRootComponent() ? McpAutoEdit::TrackOf(Sequence, *Actor) : McpAutoEdit::FPoseTrack();
        if (Track.Sections.Num() > 0 && !Out.ContainsByPredicate([Actor](const McpAutoEdit::FPoseTrack& Had) { return Had.Actor == Actor; }))
        {
            Out.Add(MoveTemp(Track));
        }
    }
    return Out;
}

int32 AttachDepth(const AActor& Actor)
{
    int32 Depth = 0;
    for (const AActor* Up = Actor.GetAttachParentActor(); Up; Up = Up->GetAttachParentActor())
    {
        ++Depth;
    }
    return Depth;
}
} // namespace

// The camera's view at Time: its lens's place on the actor carried to where the sequence has the actor.
FLensView LensViewAt(ULevelSequence& Sequence, AActor& Camera, FFrameTime Time)
{
    FLensView Out;
    const FTransform Pose = McpAutoEdit::PoseAt(McpAutoEdit::TrackOf(Sequence, Camera), Time);
    if (UCameraComponent* Lens = Camera.FindComponentByClass<UCameraComponent>())
    {
        FMinimalViewInfo View;
        Lens->GetCameraView(0.f, View);
        Out.Fov = FovAt(Sequence, Camera, *Lens, Time, View.FOV);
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

// The rendered frames in Folder by frame number: the last run of digits in each file's name. A file reached through a
// link is left out: the link would carry the read out of the project.
TMap<int64, FString> FramesIn(const FString& Folder)
{
    TArray<FString> Files;
    IFileManager::Get().FindFilesRecursive(Files, *Folder, TEXT("*.*"), true, false);
    Files.Sort();
    TMap<int64, FString> Out;
    for (const FString& File : Files)
    {
        const FString Ext = FPaths::GetExtension(File).ToLower();
        FString Why;
        if ((Ext != TEXT("png") && Ext != TEXT("bmp") && Ext != TEXT("jpg") && Ext != TEXT("jpeg")) || !McpValidateProjectSnapshotFilePath(File, Why))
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

TArray<FString> PosedOutsideCaller(ULevelSequence& Sequence, UWorld* World)
{
    TArray<FString> Out;
    for (const McpAutoEdit::FPoseTrack& Track : PosedTracks(Sequence, World))
    {
        if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(Track.Actor))
        {
            Out.Add(Track.Actor->GetActorLabel());
        }
    }
    return Out;
}

// Every pose is worked out and every place kept before any actor moves. A parent is posed before what hangs on it (it
// carries them along), and each actor is put back on what it hangs on, so the order they go back in does not matter.
FPosedAt::FPosedAt(ULevelSequence& Sequence, UWorld* World, FFrameTime Time)
{
    TArray<TPair<AActor*, FTransform>> Poses;
    for (const McpAutoEdit::FPoseTrack& Track : PosedTracks(Sequence, World))
    {
        if (McpCapabilityPrincipal::ActiveRequestPermitsObject(Track.Actor)) // the audit refused already when one is not
        {
            Saved.Add(Track.Actor, Track.Actor->GetRootComponent()->GetRelativeTransform());
            Poses.Add({Track.Actor, McpAutoEdit::PoseAt(Track, Time)});
        }
    }
    Poses.StableSort([](const TPair<AActor*, FTransform>& L, const TPair<AActor*, FTransform>& R) { return AttachDepth(*L.Key) < AttachDepth(*R.Key); });
    for (const TPair<AActor*, FTransform>& Pose : Poses)
    {
        Pose.Key->SetActorTransform(Pose.Value, false, nullptr, ETeleportType::TeleportPhysics);
    }
}

FPosedAt::~FPosedAt()
{
    for (const TPair<TWeakObjectPtr<AActor>, FTransform>& Pair : Saved)
    {
        if (AActor* Actor = Pair.Key.Get())
        {
            Actor->SetActorRelativeTransform(Pair.Value, false, nullptr, ETeleportType::TeleportPhysics);
        }
    }
}
} // namespace McpSeqAudit::Readback

namespace McpSeqAudit
{
bool ResolveFramesDir(const FString& Given, FString& OutDir, FString& OutError)
{
    FString ProjectDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
    FPaths::NormalizeDirectoryName(ProjectDir);
    FString Dir = Given.Replace(TEXT("{project_dir}"), *ProjectDir, ESearchCase::IgnoreCase);
    Dir = FPaths::IsRelative(Dir) ? FPaths::Combine(ProjectDir, Dir) : Dir;
    Dir = FPaths::ConvertRelativePathToFull(Dir);
    FPaths::NormalizeDirectoryName(Dir);
    FPaths::CollapseRelativeDirectories(Dir);
    FString Why; // inside the project as written and as the disk resolves it: no link on the way out of it
    if (!FPaths::IsUnderDirectory(Dir, ProjectDir) || !McpValidateProjectSnapshotFilePath(Dir, Why))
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
} // namespace McpSeqAudit
