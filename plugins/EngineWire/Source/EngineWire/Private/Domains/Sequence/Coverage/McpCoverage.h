// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Domains/Sequence/Planner/McpFrameShot.h"

class AActor;
class FMcpBridgeWebSocket;
class ULevelSequence;
class UEngineWireSubsystem;
class UWorld;

// manage_sequence compile_coverage: a scene's beats covered with camera setups the way a crew would shoot it.
//  - Setups: for each beat, cameras placed by frame_shot's solver (Lino and Christie's toric space for two subjects, the
//    sphere round one for a single) for each shot of the grammar (two-shot, over-the-shoulder either way, singles of
//    each subject at three sizes), each kept to one sector round its subject so the setups spread round the scene.
//  - Coverage: a setup covers a beat when, as the sequence plays it, the beat's main subject stays in frame and in
//    sight at the beat's start, middle and end (and its size is the beat's when one is asked); its cost is how far the
//    shot is from its framing, how hidden and how far from the size.
//  - The edit: set cover by CP-SAT (OR-Tools): a setup literal y[k] per setup, an assignment literal a[b][k] per beat
//    and setup that covers it, exactly one per beat, a[b][k] => y[k]; one side literal for the line of action (the
//    line between the scene's first two subjects), each assignment held to the side its camera stands on there, so no
//    cut crosses the line; and every pair of assignments on consecutive beats that the sequence rule set judges a jump
//    cut, a crossing or a screen-direction flip forbidden. The objective: a cost per setup used (a setup is a camera
//    to light and move) plus each beat's framing cost; among edits of equal cost, the one with the fewest cuts.
//  - Written: one CineCameraActor per setup used, bound to the sequence, and the camera cut track one section per run
//    of beats on one setup; proved by the same rules on the written cuts and each beat's shot judged again.
namespace McpCoverage
{
/** A beat and a setup that covers it: its cost, and the side of the line its camera stands on at the beat (+1 or -1;
 *  0: on the line, or the scene has no line). */
struct FCover
{
    int32 Beat = 0;
    int32 Setup = 0;
    double Cost = 0.0;
    int32 Side = 0;
};

struct FCoverModel
{
    int32 Beats = 0;
    int32 Setups = 0;
    TArray<FCover> Covers;
    double SetupCost = 1.0;
    /** Whether a cut from setup From on Beat to setup To on Beat + 1 keeps continuity (From != To). */
    TFunction<bool(int32 Beat, int32 From, int32 To)> CutAllowed;
    double Seconds = 10.0;
};

struct FCoverPlan
{
    TArray<int32> Setup;      // per beat
    TArray<int32> Used;       // the setups used, in order of first use
    int32 Side = 0;           // the side of the line taken (+1 or -1)
    double Objective = 0.0;
    bool bOptimal = false;
    int32 Variables = 0;
    int32 Constraints = 0;
    int32 ForbiddenCuts = 0;
    double Seconds = 0.0;
    TArray<int32> Uncovered;  // beats no setup covers
};

/** The cheapest edit; false with OutWhy (and OutCode NO_COVERAGE, INFEASIBLE or SOLVER_UNAVAILABLE) when there is none. */
bool SolveCover(const FCoverModel& Model, FCoverPlan& Out, FString& OutCode, FString& OutWhy);

bool Handle(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
            TSharedPtr<FMcpBridgeWebSocket> Socket, TFunctionRef<AActor*(const FString&)> Find);
} // namespace McpCoverage
