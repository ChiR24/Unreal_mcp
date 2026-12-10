// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include <atomic>
#include "Domains/Debug/WriteContracts/McpWriteCheck.h"

// Mining write contracts from the observations on disk (McpWriteMine.cpp reads them, McpWriteMineCandidates.cpp
// proposes and justifies the candidates of one scope). The method is Daikon's (Ernst et al. 2007): instantiate every
// relation of the grammar over a program point's variables, discard each one a sample falsifies, keep those that held in
// every sample and whose chance of holding by coincidence is below Alpha, split the samples on the request's own
// conditions to find the relations that hold only when a field is sent (Ernst et al., "Inference and enforcement of data
// structure consistency specifications"), and suppress the ones another implies.
namespace McpWriteContracts
{
/** One object of a stored sample: its values that differ from its class's default object, the default object's values,
 *  the default-object variables it lacks, and its numbers before the call. */
struct FStoredObject
{
    FString Key;
    FString Path;
    TSharedPtr<FJsonValue> PathValue; // Path as a value, for @<key>/@path
    const FFlat* Defaults = nullptr;
    FString ClassKey; // as classes.jsonl keys it: the archetype's path and a hash (Mining::BoundByClassLabel)
    FFlat Set;
    TSet<FString> Missing;
    FFlat Pre;
    bool bHasPre = false;
    bool bPreAll = false; // Pre holds every value (older traces kept the numbers only); no Pre then: the object was new
    TMap<FString, FString> Ids; // each inlined object's path by its prefix ("Slot." -> the slot), not a variable
};

/** One stored scope sample: its own variables and its objects, read the way the judge reads a live call. */
struct FStoredSample
{
    FFlat Vars;
    TSharedPtr<FJsonValue> SentValue; // @sent: the top-level request fields this sample sent
    TSharedPtr<FJsonValue> RepliedValue; // @replied: the reply's shape (RepliedOf), the root's for an element scope
    TArray<FStoredObject> Objects;
    /** The request values of the sample but the names it made up (Mining::MadeUpNames), as one text: samples with the
     *  same one are the same call made again, whatever the new object was called. */
    uint32 Signature = 0;
    FString Run;
    /** The traced call the sample is a scope of (its line among the observations read). */
    int32 Call = 0;
    /** Its line counted @frame/unnamed# by an older frame rule (McpWriteContractsTypes.h FrameRule). */
    bool bOlderFrame = false;
    /** Its line bound the root's names by an older rule (McpWriteContractsTypes.h BindRule). */
    bool bOlderBind = false;
    /** Its objects record which object each inlined prefix is (McpWriteContractsTypes.h IdRule). */
    bool bIds = false;
    /** Variables an older rule read that this one might read otherwise, set aside as unknown. */
    TSet<FString> SetAside;

    const TSharedPtr<FJsonValue>* Get(const FString& Var) const;
};

/** The contracts one scope's samples support (no guard), at most a few hundred before suppression. */
void MineScope(const FString& Scope, const TArray<const FStoredSample*>& Samples, double Alpha, TArray<FContract>& Out);

struct FMineOptions
{
    TArray<FString> Runs;        // trace runs to read (folders under Traces); empty: all
    TArray<FString> ExcludeRuns; // runs to leave out
    TArray<FString> EvaluateRuns; // runs held out of the mining and judged with what was mined
    TArray<FString> Capabilities; // only these; empty: all
    double Alpha = 0.01;
    int32 MaxPerCapability = 128;
    TSharedPtr<std::atomic<bool>> Stop; // set by a cancel: no run is read and no capability mined after it
};

/** What the mined contracts say of held-out runs, judged offline the way the reply funnel judges a live call. */
struct FEvaluation
{
    struct FFired
    {
        FString Capability;
        FString States;
        int32 Calls = 0;
        TArray<FString> Examples; // run, call and the value read
    };
    TArray<FString> Runs;
    int32 Calls = 0;           // held-out calls of capabilities that have contracts
    int32 FlaggedCalls = 0;    // of those, the calls a contract fails
    int32 Unjudged = 0;        // held-out calls of capabilities with no contract
    TMap<FString, TPair<int32, int32>> ByCapability; // calls, flagged
    TMap<FString, TPair<int32, int32>> ByRun;        // calls, flagged, of each held-out run
    TArray<FFired> Fired;      // most calls first
};

struct FMineReport
{
    int32 Lines = 0;
    int32 Samples = 0;
    int32 Capabilities = 0;
    int32 Contracts = 0;
    TMap<FString, int32> ByKind;
    TArray<FString> Runs;
    FEvaluation Evaluation;
};

/** Reads the traces and mines every capability's contracts. */
void MineTraces(const FMineOptions& Options, TMap<FString, TArray<FContract>>& Out, FMineReport& Report);

/** The evaluation as the reply's evaluation field. */
TSharedRef<FJsonObject> EvaluationToJson(const FEvaluation& Evaluation);

/** Writes Contracts (and the report as its provenance) to Path. */
bool WriteContractsFile(const FString& Path, const TMap<FString, TArray<FContract>>& Contracts, const FMineReport& Report, FString& OutError);
} // namespace McpWriteContracts
