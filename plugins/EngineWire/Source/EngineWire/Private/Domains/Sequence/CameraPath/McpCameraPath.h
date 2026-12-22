// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Domains/Sequence/Planner/McpFrameShot.h"
#include "Domains/Sequence/CameraPath/McpToric.h"

class AActor;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

// manage_sequence compile_camera_path and audit_camera_path: one camera, no cut, holding two subjects where they
// should be on screen the whole way as they move.
//
// compile: the camera lives in toric space (McpToric.h): at every moment its place is two angles round the subjects
// where the sequence has them then, and its rotation puts each subject on its screen point exactly, so the framing
// holds by construction while the subjects move. The path is the cheapest route through a grid of (beta, phi) over
// time, by dynamic programming: each step may move only so far (no whip), it pays for moving and for leaving the
// preferred view, and it may not stand where the camera would clip (nearer to rendered geometry than the clearance, by
// the spatial core's winding numbers and distances, or inside a subject), lose a subject behind something (sight lines
// traced), or roll past the dutch limit. The route is keyed onto one cine camera with one camera cut over the range.
//
// audit (and compile's proof): the camera as the sequence plays it, judged at every frame, explored as an explicit-state
// model (Foundation/Solvers/ModelCheck): a state is (frame, drift), the subjects running up to Drift frames
// early or late, the drift changing by at most a frame a frame. A state is unsafe when the camera clips, a subject is
// hidden past the limit, or a subject leaves the frame. The breadth-first search answers whether any play reaches an
// unsafe state and gives the shortest such play: the failing trace, frame by frame with its drift.
namespace McpCameraPath
{
/** What is wrong with a camera at one moment, if anything. */
struct FVerdict
{
    bool bSafe = true;
    FString Kind;   // clip, occluded, out_of_frame
    FString Detail;
    double Clearance = TNumericLimits<double>::Max(); // to the nearest rendered surface or subject box, cm (negative inside)
    double Occluded = 0.0;                            // the worst subject's share of sight lines blocked
};

/** The world as the planner and the checker see it, injected so both can be tested without a level. */
struct FWorld
{
    /** The subjects' centres at a time (seconds from the start). */
    TFunction<void(double Seconds, FVector& OutA, FVector& OutB)> Subjects;
    /** A camera at Location turned to Rotation at Seconds, judged (clearance, sight, the frame). */
    TFunction<FVerdict(const FVector& Location, const FQuat& Rotation, double Seconds)> Judge;
};

struct FProblem
{
    double Seconds = 4.0;
    double Step = 0.25;                      // seconds between the route's samples (and its keys)
    FVector2D ScreenA = FVector2D(-1.0 / 3.0, 0.1);
    FVector2D ScreenB = FVector2D(1.0 / 3.0, 0.1);
    McpFrameShot::FLens Lens;
    int32 Side = 0;                          // +1 right of A->B, -1 left, 0 the side the screens are upright from (the path never crosses)
    double PreferredBeta = 0.5;              // the share of (0, pi - alpha): 0.5 sees both from as far
    double PreferredPhi = FMath::DegreesToRadians(12.0); // above the level of the subjects, radians
    double MaxTurnPerSecond = FMath::DegreesToRadians(30.0); // how far each angle may move in a second
    double MaxRollDegrees = 5.0;
    int32 BetaCells = 13;
    int32 PhiCells = 15;
};

struct FPathSample
{
    double Seconds = 0.0;
    McpToric::FCoords Coords;
    FVector Location = FVector::ZeroVector;
    FQuat Rotation = FQuat::Identity;
    FVerdict Verdict;
};

struct FPath
{
    TArray<FPathSample> Samples;
    int32 Side = 0;
    double Cost = 0.0;
    int32 States = 0;      // grid states the search scored
    int32 Blocked = 0;     // of them, unsafe
    FString Error;         // empty when a safe route was found
    double BlockedAt = -1.0; // seconds: the first moment no safe place was left (no route)
};

/** The cheapest safe route (deterministic). */
FPath Plan(const FWorld& World, const FProblem& Problem);

/** When Plan samples the route: Seconds in equal steps of at most Step, both ends included. */
TArray<double> SampleTimes(const FProblem& Problem);

/** How many grid states Plan scores for Problem (each judged by the world), known before any is; a call plans at most
 *  MaxGridStates. */
int64 GridStates(const FProblem& Problem);
inline constexpr int64 MaxGridStates = 1 << 20;

/** A camera's place and rotation at each display frame, as written, and the subjects' places a frame of drift away. */
struct FCheckModel
{
    int32 Frames = 0;
    int32 Drift = 0; // frames the subjects may run early or late
    /** The display frames from each judged frame to the next (one each when empty): across a gap between cuts the drift
     *  goes on changing by a frame a frame, though only the frames either side are judged. */
    TArray<int32> Steps;
    int32 MaxStates = 1 << 20; // the search stops here, unfinished (bExhausted false)
    /** The camera judged at Frame with the subjects at frame Frame + Drift (clamped into the range). */
    TFunction<FVerdict(int32 Frame, int32 Drift)> Judge;
};

struct FTraceStep
{
    int32 Frame = 0;
    int32 Drift = 0;
};

struct FCheck
{
    bool bSafe = true;          // proved: the search was exhausted and no play reaches an unsafe state
    bool bExhausted = false;    // false: the search stopped at MaxStates, and no witness is no proof (neither safe nor unsafe)
    int32 States = 0;
    int32 Judged = 0;          // distinct (frame, drift) judged
    TArray<FTraceStep> Trace;  // the shortest play into an unsafe state (its last step)
    FVerdict Failure;          // what is wrong there
    FString Error;
};

/** The explicit-state check (McpModelCheck). */
FCheck Check(const FCheckModel& Model);

bool Handle(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
            TSharedPtr<FMcpBridgeWebSocket> Socket, TFunctionRef<AActor*(const FString&)> Find);
bool HandleAudit(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                 TSharedPtr<FMcpBridgeWebSocket> Socket, TFunctionRef<AActor*(const FString&)> Find);
} // namespace McpCameraPath
