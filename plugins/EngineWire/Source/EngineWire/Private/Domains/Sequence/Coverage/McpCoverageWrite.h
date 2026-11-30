// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Domains/Sequence/Coverage/McpCoverageScene.h"

class ULevelSequence;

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

/** The cameras spawned (labelled Prefix_1, Prefix_2, ... in order of first use) and the cut track's sections replaced, as
 *  one undo step; OutCameras per setup used. */
bool WriteCoverage(ULevelSequence& Sequence, const TArray<FSetup>& Setups, const TArray<FRun>& Runs, const FCoverPlan& Plan,
                   const FString& Prefix, TMap<int32, AActor*>& OutCameras, const TSharedPtr<FJsonObject>& Result, FString& OutCode,
                   FString& OutError);

/** The proof: each beat's shot from its camera as written judged again (covered), and each cut by the continuity rule
 *  set; fills proof on Result and answers whether it passed. Cameras null: the plan's setups are judged (dryRun). */
bool Prove(const FScene& Scene, const TArray<FBeat>& Beats, const TArray<FSetup>& Setups, const TArray<FRun>& Runs,
           const TMap<int32, AActor*>* Cameras, const FFrameRate& Display, const TSharedPtr<FJsonObject>& Result);
} // namespace McpCoverage
