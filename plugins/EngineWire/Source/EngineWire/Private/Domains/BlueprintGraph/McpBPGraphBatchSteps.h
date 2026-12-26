#pragma once

#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Domains/BlueprintGraph/McpBPGraphPrivate.h"

// One build_graph step: resolve its "$alias" references, run it through the
// ordinary single-step handler, and record the outcome. Split from the batch
// loop in McpBPGraphBatch.cpp.
namespace McpBlueprintGraphHandlers::GraphBatch
{
constexpr int32 MaxBatchSteps = 200;

struct FBatchState
{
    /** `id` of an earlier step -> the guid of the node it created. */
    TMap<FString, FString> Aliases;
    /** Left edge of the grid auto-placed nodes fill, right of existing nodes. */
    float OriginX = 0.0f;
    int32 AutoPlaced = 0;
    /** Guids of the nodes placed on that grid, for SettleAutoPlacedNodes. */
    TArray<FString> AutoPlacedGuids;
    /** pinDefaults on a pin still a wildcard when its node was made (Array_Set's Item): set once the batch's links
     *  have given it a type, after the last step, and reported on the row (Entry) of the step that made
     *  its node. */
    struct FDeferredDefault
    {
        int32 Index = 0;
        FString Guid, Pin, StepId;
        TSharedPtr<FJsonObject> Payload;
        TSharedPtr<FJsonValue> Value;
        TSharedPtr<FJsonObject> Entry;
    };
    TArray<FDeferredDefault> Deferred;
    const TArray<TSharedPtr<FJsonValue>>* Steps = nullptr;
    /** The add_variable and add_function steps whose compile waits for the last of their run (McpBPGraphBatchHold.cpp). */
    TArray<int32> Held;
    /** The earlier step that turned out wrong after a later one ran: a deferred literal, a held variable's default.
     *  INDEX_NONE while none has. */
    int32 FailedIndex = INDEX_NONE;
};

/**
 * Runs operations[Index] and fills Entry with its outcome. Returns an empty
 * string on success, otherwise the reason, with OutErrorCode set.
 */
FString RunBatchStep(const FActionContext& Context, FBatchState& State,
                     const TSharedPtr<FJsonValue>& StepValue, int32 Index,
                     const TSharedPtr<FJsonObject>& Entry, const TSharedPtr<FJsonObject>& NodeIds,
                     FString& OutErrorCode);

/** Whether operations[Index] leaves its compile to the step after it: both add a variable or a function (McpBPGraphBatchHold.cpp). */
bool HoldsCompile(const FActionContext& Context, FBatchState& State, int32 Index);

/** After the last step of such a run: the compile, when that step had none to make, then what each held variable was asked
 *  for. Empty when all is as asked; else the reason, with OutErrorCode and State.FailedIndex set. */
FString SettleHeld(const FActionContext& Context, FBatchState& State, FString& OutErrorCode);

/** Runs one step's handler in-process (McpBPGraphBatchPlacement.cpp) and hands
 *  back the reply it parked instead of sent; OutPins describes the pins of a node the step created. */
FMcpCapturedResponse RunStep(const FActionContext& Parent, const TSharedPtr<FJsonObject>& Payload,
                             const FString& Edit, const FString& StepId, FString& OutPins);

/** RunStep for a step that may create a node: auto-placed when it names no position, and moved to a free
 *  slot, with a placementWarning naming where it went, when the position it named overlaps a node. */
FMcpCapturedResponse RunPlacedStep(const FActionContext& Parent, FBatchState& State,
                                   const TSharedPtr<FJsonObject>& Payload, const FString& Edit,
                                   const FString& StepId, FString& OutPins);

/** The payload one step is sent (McpBPGraphBatchCheck.cpp): the batch's shared fields under the step's own, with
 *  from/to "$id.Pin" shorthand expanded. */
TSharedPtr<FJsonObject> BuildStepPayload(const TSharedPtr<FJsonObject>& Batch, const TSharedPtr<FJsonObject>& Step,
                                         const FString& Edit);

/** The payload of a sub-step on the node a create step made: the step's Blueprint and graph, and the node. */
TSharedPtr<FJsonObject> NodeStepPayload(const TSharedPtr<FJsonObject>& StepPayload, const FString& Guid);

/** Replaces each "$id" node reference in Payload with what State knows for it; false, with OutError listing the
 *  ids defined so far, for one no earlier step defined. */
bool ResolveStepAliases(const FBatchState& State, const TSharedPtr<FJsonObject>& Payload, FString& OutError);

/** The step a failed RunBatchStep (operations[Index]) stopped the batch at: Index, or the earlier step whose deferred
 *  literal failed after the last step. Its row in Results, one per step that ran, is moved last and given success
 *  false and Error, so the batch's undo and its reply read it as the failing one. */
int32 FailStep(const FBatchState& State, int32 Index, const FString& Error, TArray<TSharedPtr<FJsonValue>>& Results);

/** Runs PrecheckSteps and sends its refusal (marked dryRun when bDryRun); true when the batch may go on. */
bool PassesPrecheck(const FActionContext& Context, const TArray<TSharedPtr<FJsonValue>>& Steps, bool bDryRun);

/** dryRun, after the pre-check passed: resolves every "$id" against the steps before it and looks up every node named
 *  by guid, runs nothing, and replies with every problem found (or the steps checked and the nodes it would create). */
bool AnswerDryRun(const FActionContext& Context, const TArray<TSharedPtr<FJsonValue>>& Steps);

/** Synchronous, non-destructive edits only; the member steps are among them. */
bool IsBatchableEdit(const FString& Edit);

/** Fields of a member step (add_variable, add_function, ...) its action does not read, which would be dropped
 *  without a word; empty when it reads them all. */
FString DescribeUnreadMemberKeys(const TSharedPtr<FJsonObject>& Step, const FString& Edit);

/** Why a step whose edit IsBatchableEdit refuses cannot run, listing the edits that can. */
FString DescribeUnbatchableEdit(const FString& Edit);

/** Every function, variable, dispatcher and async factory the steps name must resolve before
 *  any step runs; add_variable, add_function, add_event and add_event_dispatcher steps declare
 *  theirs for later steps. Empty on success, else the reason with OutIndex and OutCode set. */
FString PrecheckSteps(const FActionContext& Context, const TArray<TSharedPtr<FJsonValue>>& Steps,
                      int32& OutIndex, FString& OutCode);

/** One step of that pre-check: a set_node_property Expression the node cannot parse is described (one at step 7
 *  stopped the batch with 7 nodes made); an add_variable of a bool is noted in DeclaredBools for the steps after
 *  it. Empty for every other step. */
FString DescribeExpressionStep(const UBlueprint* Blueprint, const FJsonObject& Step, TSet<FName>& DeclaredBools);

/** add_variable, add_function, add_event and add_event_dispatcher run their ordinary member
 *  handler (which compiles, so later steps can use what it made; HoldsCompile). False for any other edit. */
bool RunBlueprintMemberStep(const FActionContext& Parent, const FString& Edit, const FString& StepId,
                            const TSharedPtr<FJsonObject>& Payload);

/** build_graph's body after the subAction check: checks, runs every step, and replies.
 *  bCompile false leaves the compile and the save to the caller (McpBlueprintBehaviour). */
bool RunGraphBatch(FActionContext& Context, int32 MaxSteps, bool bCompile);

/** A node of Blueprint by guid text, in any of its graphs. */
UEdGraphNode* FindBatchNode(UBlueprint* Blueprint, const FString& Guid);

/** Once every step ran, moves each auto-placed node beside a node it is wired to (arrange_nodes too).
 *  Returns the nodes that found no wired neighbour to settle by, or no free slot, and did not move. */
TArray<UEdGraphNode*> SettleAutoPlacedNodes(UBlueprint* Blueprint, const FBatchState& State);
}
