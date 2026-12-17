// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Domains/Sequence/CameraPath/McpCameraPath.h"
#include "Domains/Geometry/McpGeometryHandlers.h"
#include "Domains/Sequence/Coverage/McpCoverageScene.h"

#if MCP_HAS_FULL_GEOMETRY_SCRIPT
class FMcpContainment;
#endif

// The level as the camera path sees it (McpCameraPath.h): the two subjects as the sequence plays them, and what a camera
// may not do among the rest. Clearance is measured to the rendered surfaces of the static meshes near the path (the
// spatial core's fast winding numbers and nearest distances, so a camera inside a mesh with no collision is still
// found inside), to anything a sphere of the clearance would touch (landscape, brushes), and to the subjects' boxes
// where the sequence has them. Sight lines run from the camera to nine points across each subject; the level is traced
// with the subjects left out, and the other subject's box where it stands then is tested on its own.
namespace McpCameraPath
{
struct FLimits
{
    double Clearance = 40.0;   // cm
    double MaxOccluded = 0.25; // share of a subject's sight lines
    double Margin = 0.95;      // a subject's centre must land within this of the frame's edges
};

class FScene
{
public:
    FScene(UWorld& World, ULevelSequence& Sequence, AActor& A, AActor& B, const TArray<AActor*>& Ignored, const FLimits& Limits);
    ~FScene();

    /** Builds the clearance meshes of the static meshes drawn within Region; how many. */
    int32 BuildClearance(const FBox& Region);
    /** Why the clearance model is not whole (meshes near the path past the most it measures, meshes it could not read, no
     *  Geometry Script), empty when it is: a check over it that finds no failure is then no proof. */
    const FString& Unmeasured() const { return NotMeasured; }

    /** Time held inside the playback range: before its start to its first frame, after it to its last display frame. */
    FFrameTime ClampToPlayback(FFrameTime Time) const;
    /** The sequence time Seconds into the playback range, held at its last display frame. */
    FFrameTime TimeAt(double Seconds) const;
    double SecondsOf(FFrameTime Time) const;
    void SubjectsAt(FFrameTime Time, FVector& OutA, FVector& OutB) const;
    FBox BoxAt(int32 Subject, FFrameTime Time) const { return Coverage.BoxAt(Subject, Time); }

    /** A camera at Location turned Rotation with Lens, the subjects as they are at Time. */
    FVerdict Judge(const FVector& Location, const FQuat& Rotation, const McpFrameShot::FLens& Lens, FFrameTime Time) const;

    const FLimits Limits;

private:
    double Clearance(const FVector& Location, FFrameTime Time) const;
    double Hidden(const FVector& Camera, int32 Subject, FFrameTime Time) const;

    UWorld& World;
    ULevelSequence& Sequence;
    McpCoverage::FScene Coverage;
    FCollisionQueryParams Params;
    TSet<const AActor*> Skipped; // the subjects (and what hangs on them) and the actors the caller leaves out
    FFrameNumber Start;
    FFrameTime Last; // the last display frame of the playback range
    FString NotMeasured;
#if MCP_HAS_FULL_GEOMETRY_SCRIPT
    TArray<TUniquePtr<FMcpContainment>> Meshes;
#endif
};

/** The lens of a cine camera at FocalLength, with the default filmback (or Camera's own when given). */
McpFrameShot::FLens CineLens(double FocalLength, const AActor* Camera = nullptr);
} // namespace McpCameraPath
