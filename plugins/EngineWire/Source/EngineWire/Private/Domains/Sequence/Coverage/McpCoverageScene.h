// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "CollisionQueryParams.h"
#include "Domains/Sequence/Audit/McpSeqAudit.h"
#include "Domains/Sequence/Planner/McpAutoEditPose.h"
#include "Domains/Sequence/Coverage/McpCoverage.h"

class ULevelSequence;
class UPrimitiveComponent;
class UWorld;

// compile_coverage's scene (McpCoverage.h): the subjects as the sequence plays them, the setups placed per beat, what
// each covers, and the cut between two setups as the continuity rules see it.
namespace McpCoverage
{
enum class EShotSize : uint8 { Close, Medium, Wide };
constexpr double ShotFill[] = {0.9, 0.55, 0.25};   // the share of the frame each size fills (frame_shot's)
constexpr double ShotLens[] = {85.0, 50.0, 24.0};  // and its focal length, mm
const TCHAR* const ShotSizeName[] = {TEXT("close"), TEXT("medium"), TEXT("wide")};

struct FBeat
{
    FFrameNumber Start;          // ticks
    FFrameNumber End;
    TArray<int32> Subjects;      // into the scene's subjects; the first is the beat's main subject
    int32 Size = INDEX_NONE;     // EShotSize, or any
};

/** Where in Beat its cover is judged at U: 0 its first tick, 1 its last (the end is the next beat's first tick, so the
 *  last one played in it is the one before), between them that share of the way from its start to its end. */
inline FFrameTime BeatTimeAt(const FBeat& Beat, double U)
{
    return U >= 1.0 ? FMath::Max(FFrameTime(Beat.Start), FFrameTime(Beat.End - 1))
                    : FFrameTime(Beat.Start) + (FFrameTime(Beat.End) - FFrameTime(Beat.Start)) * static_cast<float>(U);
}

struct FSetup
{
    FTransform Camera;
    McpFrameShot::FLens Lens;
    double FocalLength = 35.0;
    double FocusDistance = 0.0;
    int32 Size = INDEX_NONE;
    FString Grammar;             // two_shot, over_shoulder, single
    TArray<int32> Framed;        // the subjects it was placed on
    double HorizontalFov() const { return FMath::RadiansToDegrees(2.0 * FMath::Atan(Lens.TanHalfH)); }
};

/** An actor the sequence moves (a subject, what hangs on one, or anything else it keys a transform for, and what hangs
 *  below that): every sight line's trace of the level leaves it out, and its parts that stop a sight line are traced
 *  where the sequence has it, each end carried into where it stands in the level. */
struct FMovedSight
{
    int32 Subject = INDEX_NONE;  // the subject it is or hangs on, whose own sight lines it never blocks
    McpAutoEdit::FPoseTrack Track;
    TArray<UPrimitiveComponent*> Parts;
};

struct FScene
{
    const UWorld* World = nullptr;
    TArray<AActor*> Subjects;
    TArray<McpAutoEdit::FPoseTrack> Tracks;
    TArray<FBox> Boxes;          // as each stands in the level
    TArray<FCollisionQueryParams> Sight;
    TArray<FMovedSight> Moved;
    FFrameRate Ticks;
    FBox BoxAt(int32 Subject, FFrameTime Time) const;
    /** The share of the nine sight lines from Camera to Subject's box at Time that something blocks: the level as it
     *  stands, and what the sequence moves where it has it at Time (McpCoverageSight.cpp). */
    double HiddenAt(int32 Subject, const FVector& Camera, FFrameTime Time) const;
    FVector ForwardAt(int32 Subject, FFrameTime Time) const;
    FVector VelocityAt(int32 Subject, FFrameTime Time) const; // cm/s
    /** +1 or -1: the side of the line from the first subject to the second Location stands on at Time; 0 within 5
     *  degrees of the line, or with one subject. */
    int32 SideAt(const FVector& Location, FFrameTime Time) const;
};

void BuildScene(UWorld& World, ULevelSequence& Sequence, const TArray<AActor*>& Subjects, FScene& Out);
/** What the sequence moves, for the sight lines (McpCoverageSight.cpp): BuildScene's last step. */
void FindMovedSight(UWorld& World, ULevelSequence& Sequence, FScene& Out);
/** The nine points a sight line from Camera runs to across Box (its middle and a 3 x 3 grid as seen from there):
 *  frame_shot's HiddenShare's, for the sight lines judged in time. */
TArray<FVector, TInlineAllocator<9>> SightPoints(const FVector& Camera, const FBox& Box);
/** Every setup the grammar places for every beat, at the beat's middle: each distinct shot once (a beat that poses its
 *  subjects as an earlier one did shares that beat's setups), and none whose camera would stand inside something solid. */
TArray<FSetup> MakeSetups(const FScene& Scene, const TArray<FBeat>& Beats);
/** Whether Setup covers Beat as the sequence plays it (its main subject framed and in sight at its start, middle and
 *  end, its size the beat's when asked), with the cost and the camera's side of the line; OutWhy when not. */
bool CoverOf(const FScene& Scene, const FSetup& Setup, int32 BeatIndex, const FBeat& Beat, FCover& Out, FString* OutWhy = nullptr);
/** A cut into Into from camera From to camera To, as audit_sequence's continuity rules see it (the outgoing camera on
 *  the frame before, the main subject the scene's first, the line to its second). */
McpSeqAudit::FCutView CutView(const FScene& Scene, const FTransform& From, double FromFov, const FTransform& To, double ToFov, FFrameNumber At);
} // namespace McpCoverage
