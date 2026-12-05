#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonValue.h"

class FMcpCapabilityStore;
struct FMcpCapabilityRecord;

// Planners: the engines that plan and apply a lower-level capability as part of a whole job (discovery.composes, read
// back as each record's PlannedBy). A request is often phrased as the step a caller would take by hand ("set actor
// transform", "spawn actor") when the job is a whole layout an engine solves; the step's search row and its describe
// name those engines, so the caller can take the engine instead of a hundred steps.
namespace McpSearchPlanners
{
/** Each record's PlannedBy from the others' composes (FMcpCapabilityStore, once its records are loaded). */
void Link(TArray<FMcpCapabilityRecord>& Records);

/** Planners a search row says what they do of; any past these it names (morePlanners). Every planner of a step gets
 *  its line (the most any step has is 10): a caller that searches by the step cannot tell the right engine from a bare
 *  id, and the query alone ("set actor transform") does not say which job the step is part of. */
constexpr int32 MaxPerRow = 12;

/** What a planner does, for a row: its summary's first clause or sentence, at most 160 characters. */
FString Does(const FMcpCapabilityRecord& Planner);

/** Record's planners as rows {capability, does}, at most Max (0: all); those in Skip and those this engine cannot run
 *  are left out. Ordered as the search ranked them for the request (Rank: each ranked record's place), those it did not
 *  rank after, closest to Query first when the dense half of search is ready (McpDenseSearch.h), else by id. */
TArray<TSharedPtr<FJsonValue>> Rows(const FMcpCapabilityRecord& Record, const FMcpCapabilityStore& Store,
	const FString& Query, int32 Max, const TSet<FString>& Skip, const TMap<FString, int32>* Rank = nullptr);

/** A search row's planners for Query: the first MaxPerRow as {capability, does} under planners, any rest by id under
 *  morePlanners, ordered by their place in Ranked (the page's ranking); those in Shown are left out. True when the row
 *  got any. */
bool AddToRow(FJsonObject& Row, const FMcpCapabilityRecord& Record, const FMcpCapabilityStore& Store, const FString& Query,
	const TArray<const FMcpCapabilityRecord*>& Ranked, const TSet<FString>& Shown);

/** The sentence a search reply whose rows carry planners adds to its message. */
void NoteInMessage(FJsonObject& Reply);
} // namespace McpSearchPlanners
