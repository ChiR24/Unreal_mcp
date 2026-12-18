// Copyright (c) 2025 EngineWire Contributors
//
// compile_coverage's setups (McpCoverageScene.h): for each beat, at its middle, a camera placed by frame_shot's solver per
// shot of the grammar (two-shots and over-the-shoulders of its first two subjects, singles of each at its sizes, one per
// sector round the subject), each distinct shot solved once and none kept whose camera stands inside something solid.
#include "Domains/Sequence/Coverage/McpCoverageScene.h"

#include "Domains/Sequence/Planner/McpFrameShotCamera.h"
#include "GameFramework/Actor.h"

namespace McpCoverage
{
namespace CoverageSetups
{
constexpr int32 Sectors = 6;                 // singles: one setup per 60 degrees round the subject
constexpr double SectorHalf = PI / Sectors;  // radians either side of a sector's middle
constexpr double SectorWeight = 8.0;         // per squared radian outside it
constexpr double TwoShotLens = 35.0;
constexpr double OverShoulderLens = 50.0;

double WrapAngle(double A)
{
    return FMath::Atan2(FMath::Sin(A), FMath::Cos(A));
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

// The whole question a shot puts to the solver, every number exactly (its subjects' boxes and facing, screen points, fill,
// lens and sector): beats that pose the framed subjects alike ask the same one.
FString ShotKey(const McpFrameShot::FProblem& Problem, const TArray<int32>& Framed, const FString& Grammar, int32 Size, double FocalLength, int32 Sector)
{
    FString Key = FString::Printf(TEXT("%s|%d|%d|%.17g|%.17g"), *Grammar, Size, Sector, FocalLength, Problem.Fill);
    for (int32 I = 0; I < Framed.Num(); ++I)
    {
        const McpFrameShot::FSubject& S = Problem.Subjects[I];
        const FVector2D& T = Problem.Targets[I];
        Key += FString::Printf(TEXT("|%d:%.17g,%.17g,%.17g:%.17g,%.17g,%.17g:%.17g,%.17g,%.17g:%.17g,%.17g"), Framed[I], S.Center.X, S.Center.Y, S.Center.Z,
                               S.Extent.X, S.Extent.Y, S.Extent.Z, S.Forward.X, S.Forward.Y, S.Forward.Z, T.X, T.Y);
    }
    return Key;
}

// One shot solved against the world and kept as a setup, unless the camera it finds sits inside something solid (no
// camera can stand there). A shot asked again by a later beat is the setup already placed (or refused), not a second
// solve and a copy of it, whose every cut would be judged again.
void Place(const FScene& Scene, FFrameTime Time, McpFrameShot::FProblem& Problem, const TArray<int32>& Framed, const FString& Grammar,
           int32 Size, double FocalLength, int32 Sector, TSet<FString>& Placed, TArray<FSetup>& Out)
{
    const FString Key = ShotKey(Problem, Framed, Grammar, Size, FocalLength, Sector);
    if (Placed.Contains(Key))
    {
        return;
    }
    Problem.Lens = LensFor(FocalLength);
    TArray<AActor*> Actors;
    TArray<FBox> Boxes;
    for (const int32 S : Framed)
    {
        Actors.Add(Scene.Subjects[S]);
        Boxes.Add(Scene.BoxAt(S, Time));
    }
    const McpFrameShot::FShot Shot = McpFrameShot::SolveInWorld(*Scene.World, Problem, Actors, Boxes, nullptr);
    Placed.Add(Key);
    if (Shot.bInside)
    {
        return;
    }
    FSetup& Setup = Out.AddDefaulted_GetRef();
    Setup.Camera = FTransform(Shot.Rotation, Shot.Location);
    Setup.Lens = Problem.Lens;
    Setup.FocalLength = FocalLength;
    Setup.FocusDistance = FVector::Dist(Shot.Location, Boxes[0].GetCenter());
    Setup.Size = Size;
    Setup.Grammar = Grammar;
    Setup.Framed = Framed;
}
} // namespace CoverageSetups

TArray<FSetup> MakeSetups(const FScene& Scene, const TArray<FBeat>& Beats)
{
    using namespace CoverageSetups;
    TArray<FSetup> Out;
    TSet<FString> Placed;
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
                Place(Scene, Middle, Two, {P, Q}, TEXT("two_shot"), INDEX_NONE, TwoShotLens, INDEX_NONE, Placed, Out);
                for (const bool bQFront : {false, true})
                {
                    // The subject faced sits a third in; the one whose shoulder it is, near the frame's other edge, low.
                    McpFrameShot::FProblem Over;
                    const int32 Front = bQFront ? Q : P, Back = bQFront ? P : Q;
                    Over.Subjects = {SubjectAt(Scene, Front, Middle), SubjectAt(Scene, Back, Middle)};
                    const double X = bSwap ? -1.0 : 1.0;
                    Over.Targets = {FVector2D(X / 3.0, 0.05), FVector2D(-X * 0.7, -0.25)};
                    Place(Scene, Middle, Over, {Front, Back}, TEXT("over_shoulder"), static_cast<int32>(EShotSize::Medium), OverShoulderLens, INDEX_NONE, Placed, Out);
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
                    Place(Scene, Middle, One, {S}, TEXT("single"), Size, ShotLens[Size], Sector, Placed, Out);
                }
            }
        }
    }
    return Out;
}
} // namespace McpCoverage
