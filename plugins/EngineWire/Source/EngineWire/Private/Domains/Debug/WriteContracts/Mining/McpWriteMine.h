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
    TSet<FString> Missing; // not read after the call, or masked in the trace: unknown, not the default
    FFlat Pre;
    TSet<FString> PreMasked; // masked in the trace's pre: unknown, not the default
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
    /** The same with the made-up names kept: a new object under a new name is a new observation of what the call writes
     *  into the object it makes, though not of what a fixture lends it (Mining::Constants). */
    uint32 NamedSignature = 0;
    FString Run;
    /** The traced call the sample is a scope of (its line among the observations read). */
    int32 Call = 0;
    /** The frame rule its line counted @frame/unnamed# by (McpWriteContractsTypes.h FrameRule; 0 before lines said). */
    int32 FrameRead = FrameRule;
    /** The rule its line bound the root's names by (McpWriteContractsTypes.h BindRule; 0 before lines said). */
    int32 BindRead = BindRule;
    /** Its objects record which object each inlined prefix is (McpWriteContractsTypes.h IdRule). */
    bool bIds = false;
    /** Variables an older rule read that this one might read otherwise, set aside as unknown, each with the rule whose
     *  change it is: what the rules before that one read of it is unknown (DropCensored), what it and later ones read is
     *  not (bind rule 3's change leaves a rule 2 line's @exists as it was, rule 2's change does not). */
    TMap<FString, int32> SetAside;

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
    int32 KeptCapabilities = 0; // a mine of named capabilities: others kept from the file
    int32 Contracts = 0;
    TMap<FString, int32> ByKind;
    TArray<FString> Runs;
    FEvaluation Evaluation;
    /** Set when nothing may be written: a run named that is not there, or a trace file that could not be read. */
    FString Error;
    FString ErrorCode;
};

/** Reads the traces and mines every capability's contracts. */
void MineTraces(const FMineOptions& Options, TMap<FString, TArray<FContract>>& Out, FMineReport& Report);

/** The evaluation as the reply's evaluation field. */
TSharedRef<FJsonObject> EvaluationToJson(const FEvaluation& Evaluation);

/** The report as the mine reply's fields: counts, byKind, runs and, with held-out runs, evaluation. */
void MineReportToJson(const FMineReport& Report, const TSharedPtr<FJsonObject>& Out);

/** Runs Work on a thread of its own, then the reply it returns on the game thread (McpWriteMineJob.cpp): false while
 *  another mine runs or once StopMining ran. Stop is set by StopMining. */
bool LaunchMine(const TSharedPtr<std::atomic<bool>>& Stop, TFunction<TFunction<void()>()> Work);

/** Stops a running mine and waits for its thread and its queued reply: no mine code runs after the module goes. */
void StopMining();

/** Writes Contracts (and the report as its provenance) to Path. With OnlyCapabilities, the file's contracts for every
 *  other capability are kept as they were (their count goes to Report.KeptCapabilities); the named capabilities get the
 *  newly mined contracts, or none. */
bool WriteContractsFile(const FString& Path, const TMap<FString, TArray<FContract>>& Contracts, FMineReport& Report,
                        const TArray<FString>& OnlyCapabilities, FString& OutError);
} // namespace McpWriteContracts
