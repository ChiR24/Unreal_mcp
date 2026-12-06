// Copyright (c) 2025 EngineWire Contributors
//
// audit_sequence's continuity check (McpSeqAudit.h): each cut of the camera cut track between two cameras found in the
// level, the cameras and subjects posed as the sequence plays them at the cut (the outgoing camera on the frame before
// it), measured by MeasureCut for rule set sequence to judge. The main subject's velocity is its move over the display
// frame before the cut.

#include "Domains/Sequence/Audit/McpSeqAudit.h"

#include "Camera/CameraComponent.h"
#include "Domains/Sequence/Planner/McpAutoEditPose.h"
#include "GameFramework/Actor.h"
#include "LevelSequence.h"
#include "MovieScene.h"
#include "Sections/MovieSceneCameraCutSection.h"
#include "Tracks/MovieSceneCameraCutTrack.h"
#include "Domains/Sequence/Cinematics/McpSeqCine.h"

namespace McpSeqAudit
{
namespace
{
AActor* Resolve(ULevelSequence& Sequence, UWorld* World, const FGuid& Guid)
{
    TArray<UObject*, TInlineAllocator<1>> Found;
    McpSequenceCinematics::LocateBindingObjects(&Sequence, Guid, World, Found);
    return Found.Num() > 0 ? Cast<AActor>(Found[0]) : nullptr;
}

// A camera actor's view at Time: its pose as played, then the camera component's place on it, and its lens.
FTransform ViewAt(ULevelSequence& Sequence, AActor& Camera, FFrameTime Time, double& OutFov)
{
    const UCameraComponent* Lens = Camera.FindComponentByClass<UCameraComponent>();
    OutFov = Lens ? Lens->FieldOfView : 90.0;
    const FTransform Pose = McpAutoEdit::PoseAt(McpAutoEdit::TrackOf(Sequence, Camera), Time);
    return Lens ? Lens->GetComponentTransform().GetRelativeTransform(Camera.GetActorTransform()) * Pose : Pose;
}

FVector CentreAt(ULevelSequence& Sequence, AActor& Actor, FFrameTime Time)
{
    // The bounds centre's offset from the actor's origin, carried to where the sequence has the actor.
    FVector Origin, Extent;
    Actor.GetActorBounds(true, Origin, Extent);
    const FVector Offset = Actor.GetActorTransform().InverseTransformPosition(Origin);
    return McpAutoEdit::PoseAt(McpAutoEdit::TrackOf(Sequence, Actor), Time).TransformPosition(Offset);
}
} // namespace

void ReadContinuity(ULevelSequence& Sequence, UWorld* World, const TArray<AActor*>& Given, FRead& Read)
{
    UMovieScene* Scene = Sequence.GetMovieScene();
    const UMovieSceneCameraCutTrack* Track = Scene ? Cast<UMovieSceneCameraCutTrack>(Scene->GetCameraCutTrack()) : nullptr;
    if (!Track || !World)
    {
        return;
    }
    TArray<const UMovieSceneCameraCutSection*> Cuts;
    for (const UMovieSceneSection* Section : Track->GetAllSections())
    {
        const UMovieSceneCameraCutSection* Cut = Cast<UMovieSceneCameraCutSection>(Section);
        if (Cut && Cut->IsActive() && Cut->HasStartFrame())
        {
            Cuts.Add(Cut);
        }
    }
    Cuts.Sort([](const UMovieSceneCameraCutSection& A, const UMovieSceneCameraCutSection& B) { return A.GetInclusiveStartFrame() < B.GetInclusiveStartFrame(); });
    TArray<AActor*> Subjects = Given;
    for (const FMovieSceneBinding& Binding : AsConst(*Scene).GetBindings())
    {
        AActor* Actor = Subjects.Num() < 2 && Given.Num() == 0 ? Resolve(Sequence, World, Binding.GetObjectGuid()) : nullptr;
        if (Actor && !Actor->FindComponentByClass<UCameraComponent>() && !Subjects.Contains(Actor))
        {
            Subjects.Add(Actor);
        }
    }
    if (Subjects.Num() == 0)
    {
        return;
    }
    const FFrameRate Ticks = Scene->GetTickResolution();
    const FFrameRate Display = Scene->GetDisplayRate();
    const FFrameTime OneFrame = FFrameRate::TransformTime(FFrameTime(1), Display, Ticks);
    for (int32 Index = 1; Index < Cuts.Num(); ++Index)
    {
        // A camera bound inside a nested sequence has its GUID, and its keys, in that sequence: looked up in this one it
        // would name another actor or none, so such a cut is counted and left unjudged.
        if (Cuts[Index - 1]->GetCameraBindingID().GetRelativeSequenceID() != MovieSceneSequenceID::Root ||
            Cuts[Index]->GetCameraBindingID().GetRelativeSequenceID() != MovieSceneSequenceID::Root)
        {
            ++Read.CutsInSubSequences;
            continue;
        }
        AActor* From = Resolve(Sequence, World, Cuts[Index - 1]->GetCameraBindingID().GetGuid());
        AActor* To = Resolve(Sequence, World, Cuts[Index]->GetCameraBindingID().GetGuid());
        if (!From || !To || From == To)
        {
            continue;
        }
        const FFrameTime At = Cuts[Index]->GetInclusiveStartFrame();
        const FFrameTime Before = At - OneFrame;
        FCutView View;
        View.From = ViewAt(Sequence, *From, Before, View.FromFov);
        View.To = ViewAt(Sequence, *To, At, View.ToFov);
        View.Main = CentreAt(Sequence, *Subjects[0], At);
        View.MainVelocity = (View.Main - CentreAt(Sequence, *Subjects[0], Before)) * Display.AsDecimal();
        if (Subjects.Num() > 1)
        {
            View.Second = CentreAt(Sequence, *Subjects[1], At);
        }
        FRead::FCut& Cut = Read.Cuts.AddDefaulted_GetRef();
        Cut.Measured = MeasureCut(View, Read.Cuts.Num() - 1, Read.Facts);
        Cut.Frame = FFrameRate::TransformTime(At, Ticks, Display).RoundToFrame().Value;
        Cut.From = From->GetActorLabel();
        Cut.To = To->GetActorLabel();
        Cut.Subject = FString::Printf(TEXT("cut at frame %d (%s to %s)"), Cut.Frame, *Cut.From, *Cut.To);
        Cut.Main = Subjects[0]->GetActorLabel();
        Cut.Second = Subjects.Num() > 1 ? Subjects[1]->GetActorLabel() : FString();
    }
}
} // namespace McpSeqAudit
