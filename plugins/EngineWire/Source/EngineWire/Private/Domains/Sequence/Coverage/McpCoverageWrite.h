// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Domains/Sequence/Coverage/McpCoverageScene.h"

class ULevelSequence;
class UMovieScene;
class UWorld;

// compile_coverage's write and proof (McpCoverage.h): the setups used spawned as cine cameras, the cut track rewritten
// one section per run of beats on one setup, and the written cuts and shots judged again.
namespace McpCoverage
{
struct FRun
{
    int32 Setup = 0;
    int32 First = 0; // beats
    int32 Last = 0;
    FFrameNumber Start;
    FFrameNumber End;
};
TArray<FRun> RunsOf(const TArray<FBeat>& Beats, const FCoverPlan& Plan);

/** A run again with the same prefix (McpCoverageReplace.cpp). */
namespace CoverageReplace
{
/** The cameras an earlier run with Prefix left on Sequence (cine cameras labelled <Prefix>_N it binds, in a level the
 *  caller may change), which a run takes the place of. */
TArray<AActor*> Earlier(ULevelSequence& Sequence, UWorld& World, const FString& Prefix);
/** The ACTOR_NAME_TAKEN refusal when an actor other than Replaced already answers to one of the Needed names
 *  (<Prefix>_1 on), as spawn refuses a name; empty when none does. */
FString NameTaken(UWorld& World, const FString& Prefix, int32 Needed, const TArray<AActor*>& Replaced);
/** Whether a camera spawned now may go where the editor spawns it, World's current level: false when that level's map
 *  is outside the paths a path-restricted caller may change (compile_coverage, and compile_camera_path's new camera). */
bool MaySpawnCamera(const UWorld& World);
/** An earlier run's camera gone, with its binding and those bound under it, in the caller's open undo step. */
FName CameraOwner(const ULevelSequence& Sequence, const AActor& Camera);
bool Retire(ULevelSequence& Sequence, UMovieScene& MovieScene, AActor& Camera);
} // namespace CoverageReplace

/** compile_coverage's request and reply (McpCoverageRequest.cpp). */
namespace CoverageHandler
{
constexpr int32 MaxSubjects = 4;
constexpr int32 MaxBeats = 64;
/** The beats, in order, within the playback range; their subjects among the scene's (all of them when not named). Empty,
 *  or what is wrong with them. */
FString ReadBeats(const TSharedPtr<FJsonObject>& Payload, const ULevelSequence& Sequence, const TArray<AActor*>& Subjects,
                  TFunctionRef<AActor*(const FString&)> Find, TArray<FBeat>& Out);
/** The reply's plan: each run's shot (camera, grammar, size, framed, beats, frames, place, lens) and the solver's figures. */
TSharedPtr<FJsonObject> DescribePlan(const FScene& Scene, const TArray<FBeat>& Beats, const TArray<FSetup>& Setups, const TArray<FRun>& Runs,
                                     const FCoverPlan& Plan, const TMap<int32, AActor*>& Cameras, const FFrameRate& Display);
} // namespace CoverageHandler

/** The cameras spawned (labelled Prefix_1, Prefix_2, ... in order of first use) and the cut track's sections replaced, as
 *  one undo step: an earlier run's cameras on the sequence go in it, and a write that fails part way is taken back
 *  whole (SPAWN_FAILED, CUT_TRACK_FAILED). OutCameras per setup used. */
bool WriteCoverage(ULevelSequence& Sequence, const TArray<FSetup>& Setups, const TArray<FRun>& Runs, const FCoverPlan& Plan,
                   const FString& Prefix, TMap<int32, AActor*>& OutCameras, const TSharedPtr<FJsonObject>& Result, FString& OutCode,
                   FString& OutError);

/** The proof: each beat's shot from its camera as written judged again (covered), and each cut by the continuity rule
 *  set; fills proof on Result and answers whether it passed. Cameras null: the plan's setups are judged (dryRun). */
bool Prove(const FScene& Scene, const TArray<FBeat>& Beats, const TArray<FSetup>& Setups, const TArray<FRun>& Runs,
           const TMap<int32, AActor*>* Cameras, const FFrameRate& Display, const TSharedPtr<FJsonObject>& Result);
} // namespace McpCoverage
