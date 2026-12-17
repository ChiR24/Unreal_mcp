// Copyright (c) 2025 EngineWire Contributors
//
// compile_coverage's scene (McpCoverageScene.h): subjects posed as the sequence plays them, setups placed by frame_shot's
// solver per shot of the grammar and sector, and each setup's cover of each beat.
#include "Domains/Sequence/Coverage/McpCoverageScene.h"

#include "Domains/ControlActor/Placement/McpPlacementMount.h"
#include "Domains/Sequence/Planner/McpFrameShotCamera.h"
#include "GameFramework/Actor.h"
#include "LevelSequence.h"
#include "MovieScene.h"

namespace McpCoverage
{
namespace CoverageScene
{
constexpr int32 Sectors = 6;                 // singles: one setup per 60 degrees round the subject
constexpr double SectorHalf = PI / Sectors;  // radians either side of a sector's middle
constexpr double SectorWeight = 8.0;         // per squared radian outside it
constexpr double TwoShotLens = 35.0;
constexpr double OverShoulderLens = 50.0;
constexpr double MainMargin = 0.9;           // the main subject's middle within this of the frame's edges
constexpr double MostHidden = 0.5;           // and no more of its sight lines blocked
constexpr double FramingWeight = 4.0;
constexpr double HiddenWeight = 3.0;
constexpr double OtherOutCost = 0.5;         // another of the beat's subjects out of frame
constexpr double SizeRange = 1.6;            // a beat's asked size: the shot's fill within this factor of it
constexpr double SideDegrees = 5.0;
const double Samples[] = {0.0, 0.5, 1.0};    // where in a beat its cover is judged: its start, middle and last tick

double WrapAngle(double A)
{
    return FMath::Atan2(FMath::Sin(A), FMath::Cos(A));
}

// The share of the frame a box spans, from its projected corners (frame_shot's measure); 10 with a corner behind.
double FillOf(const FBox& Box, const FTransform& Camera, const McpFrameShot::FLens& Lens)
{
    FVector2D Low(1e9, 1e9), High(-1e9, -1e9);
    for (int32 Corner = 0; Corner < 8; ++Corner)
    {
        const FVector P((Corner & 1) ? Box.Max.X : Box.Min.X, (Corner & 2) ? Box.Max.Y : Box.Min.Y, (Corner & 4) ? Box.Max.Z : Box.Min.Z);
        FVector2D S;
        if (!McpFrameShot::Project(P, Camera.GetLocation(), Camera.Rotator(), Lens, S))
        {
            return 10.0;
        }
        Low = FVector2D(FMath::Min(Low.X, S.X), FMath::Min(Low.Y, S.Y));
        High = FVector2D(FMath::Max(High.X, S.X), FMath::Max(High.Y, S.Y));
    }
    return FMath::Max(High.X - Low.X, High.Y - Low.Y) / 2.0;
}

McpFrameShot::FLens LensFor(double FocalLength)
{
    McpFrameShot::FFrameCamera Camera;
    FString Unused;
    McpFrameShot::ReadCamera(nullptr, FString(), FocalLength, FocalLength, Camera, Unused); // a CineCameraActor's default filmback
    return Camera.Lens;
}

McpFrameShot::FSubject SubjectAt(const FScene& Scene, int32 Index, FFrameTime Time)
{
    const FBox Box = Scene.BoxAt(Index, Time);
    return {Box.GetCenter(), Box.GetExtent(), Scene.ForwardAt(Index, Time)};
}

// One shot solved against the world and kept as a setup.
void Place(const FScene& Scene, int32 BeatIndex, FFrameTime Time, McpFrameShot::FProblem& Problem, const TArray<int32>& Framed,
           const FString& Grammar, int32 Size, double FocalLength, TArray<FSetup>& Out)
{
    Problem.Lens = LensFor(FocalLength);
    TArray<AActor*> Actors;
    TArray<FBox> Boxes;
    for (const int32 S : Framed)
    {
        Actors.Add(Scene.Subjects[S]);
        Boxes.Add(Scene.BoxAt(S, Time));
    }
    const McpFrameShot::FShot Shot = McpFrameShot::SolveInWorld(*Scene.World, Problem, Actors, Boxes, nullptr);
    FSetup& Setup = Out.AddDefaulted_GetRef();
    Setup.Camera = FTransform(Shot.Rotation, Shot.Location);
    Setup.Lens = Problem.Lens;
    Setup.FocalLength = FocalLength;
    Setup.FocusDistance = FVector::Dist(Shot.Location, Boxes[0].GetCenter());
    Setup.Beat = BeatIndex;
    Setup.Size = Size;
    Setup.Grammar = Grammar;
    Setup.Framed = Framed;
}
} // namespace CoverageScene

FBox FScene::BoxAt(int32 Subject, FFrameTime Time) const
{
    const FTransform Pose = McpAutoEdit::PoseAt(Tracks[Subject], Time);
    return Boxes[Subject].TransformBy(Tracks[Subject].Rest.Inverse() * Pose);
}

FVector FScene::ForwardAt(int32 Subject, FFrameTime Time) const
{
    return McpAutoEdit::PoseAt(Tracks[Subject], Time).GetRotation().GetForwardVector();
}

FVector FScene::VelocityAt(int32 Subject, FFrameTime Time) const
{
    const FFrameTime Step = Ticks.AsFrameTime(0.05);
    return (BoxAt(Subject, Time + Step).GetCenter() - BoxAt(Subject, Time - Step).GetCenter()) / 0.1;
}

int32 FScene::SideAt(const FVector& Location, FFrameTime Time) const
{
    if (Subjects.Num() < 2)
    {
        return 0;
    }
    const FVector Main = BoxAt(0, Time).GetCenter();
    const FVector Line = (BoxAt(1, Time).GetCenter() - Main).GetSafeNormal2D();
    const FVector To = (Location - Main).GetSafeNormal2D();
    const double Cross = FVector::CrossProduct(Line, To).Z; // as audit_sequence reads it, seen from above
    return FMath::Abs(Cross) < FMath::Sin(FMath::DegreesToRadians(CoverageScene::SideDegrees)) ? 0 : (Cross > 0.0 ? 1 : -1);
}

void BuildScene(const UWorld& World, ULevelSequence& Sequence, const TArray<AActor*>& Subjects, FScene& Out)
{
    Out.World = &World;
    Out.Subjects = Subjects;
    Out.Ticks = Sequence.GetMovieScene()->GetTickResolution();
    for (AActor* Subject : Subjects)
    {
        Out.Tracks.Add(McpAutoEdit::TrackOf(Sequence, *Subject));
        const FBox Drawn = McpPlacement::DrawnBounds(*Subject);
        Out.Boxes.Add(Drawn.IsValid ? Drawn : FBox::BuildAABB(Subject->GetActorLocation(), FVector(50.0)));
        FCollisionQueryParams& Params = Out.Sight.Add_GetRef(FCollisionQueryParams(SCENE_QUERY_STAT(McpCoverageSight), true, Subject));
        TArray<AActor*> Attached;
        Subject->GetAttachedActors(Attached);
        Params.AddIgnoredActors(Attached);
    }
}

TArray<FSetup> MakeSetups(const FScene& Scene, const TArray<FBeat>& Beats)
{
    using namespace CoverageScene;
    TArray<FSetup> Out;
    for (int32 B = 0; B < Beats.Num(); ++B)
    {
        const FBeat& Beat = Beats[B];
        const FFrameTime Middle = FFrameTime(Beat.Start) + (FFrameTime(Beat.End) - FFrameTime(Beat.Start)) * 0.5f;
        // Two subjects: the two-shot either way round, and over each one's shoulder either way round (toric space).
        if (Beat.Subjects.Num() >= 2)
        {
            const int32 P = Beat.Subjects[0], Q = Beat.Subjects[1];
            for (const bool bSwap : {false, true})
            {
                McpFrameShot::FProblem Two;
                Two.Subjects = {SubjectAt(Scene, P, Middle), SubjectAt(Scene, Q, Middle)};
                Two.Targets = {FVector2D(bSwap ? 1.0 / 3.0 : -1.0 / 3.0, 0.0), FVector2D(bSwap ? -1.0 / 3.0 : 1.0 / 3.0, 0.0)};
                Place(Scene, B, Middle, Two, {P, Q}, TEXT("two_shot"), INDEX_NONE, TwoShotLens, Out);
                for (const bool bQFront : {false, true})
                {
                    // The subject faced sits a third in; the one whose shoulder it is, near the frame's other edge, low.
                    McpFrameShot::FProblem Over;
                    const int32 Front = bQFront ? Q : P, Back = bQFront ? P : Q;
                    Over.Subjects = {SubjectAt(Scene, Front, Middle), SubjectAt(Scene, Back, Middle)};
                    const double X = bSwap ? -1.0 : 1.0;
                    Over.Targets = {FVector2D(X / 3.0, 0.05), FVector2D(-X * 0.7, -0.25)};
                    Place(Scene, B, Middle, Over, {Front, Back}, TEXT("over_shoulder"), static_cast<int32>(EShotSize::Medium), OverShoulderLens, Out);
                }
            }
        }
        // Singles of each of the beat's subjects, at each size (the beat's own when it asks one), one per sector.
        for (const int32 S : Beat.Subjects)
        {
            const McpFrameShot::FSubject Subject = SubjectAt(Scene, S, Middle);
            const double Facing = FMath::Atan2(Subject.Forward.Y, Subject.Forward.X);
            for (int32 Size = 0; Size < 3; ++Size)
            {
                if ((Beat.Size != INDEX_NONE && Size != Beat.Size) || (Beat.Size == INDEX_NONE && Beat.Subjects.Num() >= 2 && Size == static_cast<int32>(EShotSize::Wide)))
                {
                    continue; // a dialogue's wide is its two-shot
                }
                for (int32 Sector = 0; Sector < Sectors; ++Sector)
                {
                    const double Centre = Facing + 2.0 * PI * Sector / Sectors;
                    const FVector Toward(FMath::Cos(Centre), FMath::Sin(Centre), 0.0);
                    // Lead room: a subject facing screen right sits on the left third.
                    const double Turn = FVector::DotProduct(Subject.Forward, FVector::CrossProduct(FVector::UpVector, -Toward));
                    McpFrameShot::FProblem One;
                    One.Subjects = {Subject};
                    One.Targets = {FVector2D(Turn > 0.0 ? -1.0 / 3.0 : 1.0 / 3.0, 0.0)};
                    One.Fill = ShotFill[Size];
                    const FVector At = Subject.Center;
                    One.Extra = [At, Centre](const FVector& Camera)
                    {
                        const double Off = FMath::Abs(WrapAngle(FMath::Atan2(Camera.Y - At.Y, Camera.X - At.X) - Centre));
                        return SectorWeight * FMath::Square(FMath::Max(0.0, Off - SectorHalf));
                    };
                    Place(Scene, B, Middle, One, {S}, TEXT("single"), Size, ShotLens[Size], Out);
                }
            }
        }
    }
    return Out;
}

bool CoverOf(const FScene& Scene, const FSetup& Setup, int32 BeatIndex, const FBeat& Beat, FCover& Out, FString* OutWhy)
{
    using namespace CoverageScene;
    Out = FCover();
    Out.Beat = BeatIndex;
    const int32 Main = Beat.Subjects[0];
    const auto Fail = [OutWhy](const FString& Why)
    {
        if (OutWhy)
        {
            *OutWhy = Why;
        }
        return false;
    };
    if (!Setup.Framed.Contains(Main))
    {
        return Fail(TEXT("not placed on the beat's main subject"));
    }
    double Cost = 0.0;
    for (const double U : Samples)
    {
        // The end is the next beat's first tick: the last one played in this beat is the one before it. The middle is
        // the half-open span's own midpoint, not halfway to that last tick.
        const FFrameTime Start(Beat.Start);
        const FFrameTime Span = FFrameTime(Beat.End) - Start;
        const FFrameTime Offset = U == 0.5 ? Span * static_cast<float>(U) : (FFrameTime(Beat.End - 1) - Start) * static_cast<float>(U);
        const FFrameTime Time = FMath::Max(Start, Start + Offset);
        const FBox Box = Scene.BoxAt(Main, Time);
        FVector2D Screen;
        if (!McpFrameShot::Project(Box.GetCenter(), Setup.Camera.GetLocation(), Setup.Camera.Rotator(), Setup.Lens, Screen) ||
            FMath::Abs(Screen.X) > MainMargin || FMath::Abs(Screen.Y) > MainMargin)
        {
            return Fail(FString::Printf(TEXT("the main subject leaves the frame %.0f%% into the beat"), U * 100.0));
        }
        const double Hidden = McpFrameShot::HiddenShare(*Scene.World, Scene.Sight[Main], Setup.Camera.GetLocation(), Box);
        if (Hidden > MostHidden)
        {
            return Fail(FString::Printf(TEXT("the main subject is hidden %.0f%% into the beat"), U * 100.0));
        }
        Cost += (FramingWeight * (FMath::Square(FMath::Abs(Screen.X) - 1.0 / 3.0) + 0.25 * FMath::Square(Screen.Y)) + HiddenWeight * Hidden) / UE_ARRAY_COUNT(Samples);
        for (int32 I = 1; I < Beat.Subjects.Num(); ++I)
        {
            FVector2D Other;
            const bool bIn = McpFrameShot::Project(Scene.BoxAt(Beat.Subjects[I], Time).GetCenter(), Setup.Camera.GetLocation(), Setup.Camera.Rotator(), Setup.Lens, Other) &&
                             FMath::Abs(Other.X) <= 1.0 && FMath::Abs(Other.Y) <= 1.0;
            Cost += bIn ? 0.0 : OtherOutCost / UE_ARRAY_COUNT(Samples);
        }
        if (Beat.Size != INDEX_NONE)
        {
            const double Ratio = FillOf(Box, Setup.Camera, Setup.Lens) / ShotFill[Beat.Size];
            if (Ratio > SizeRange || Ratio < 1.0 / SizeRange)
            {
                return Fail(FString::Printf(TEXT("not a %s shot %.0f%% into the beat"), ShotSizeName[Beat.Size], U * 100.0));
            }
            Cost += FMath::Square(FMath::Loge(Ratio)) / UE_ARRAY_COUNT(Samples);
        }
    }
    Out.Cost = Cost;
    Out.Side = Scene.SideAt(Setup.Camera.GetLocation(), FFrameTime(Beat.Start) + (FFrameTime(Beat.End) - FFrameTime(Beat.Start)) * 0.5f);
    return true;
}

McpSeqAudit::FCutView CutView(const FScene& Scene, const FTransform& From, double FromFov, const FTransform& To, double ToFov, FFrameNumber At)
{
    McpSeqAudit::FCutView View;
    View.From = From;
    View.To = To;
    View.FromFov = FromFov;
    View.ToFov = ToFov;
    View.Main = Scene.BoxAt(0, FFrameTime(At)).GetCenter();
    if (Scene.Subjects.Num() > 1)
    {
        View.Second = Scene.BoxAt(1, FFrameTime(At)).GetCenter();
    }
    View.MainVelocity = Scene.VelocityAt(0, FFrameTime(At));
    return View;
}
} // namespace McpCoverage
