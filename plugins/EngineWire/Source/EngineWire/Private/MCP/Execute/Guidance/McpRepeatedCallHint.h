#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

struct FMcpCapabilityRecord;

// A model asks one thing a call where one call would take the lot: in recorded runs a third of a small model's calls sat
// in runs of five or more of one capability, 146 of them one function lookup at a time. The third call of such a run
// carries a hint that names the list the capability takes, once a run.
namespace McpRepeatedCallHint
{
/** The list parameter of Record that takes, in one call, what calls that differed only in Changed asked one by one, in the
 *  words of the hint; empty when there is none. A list counts when its own description says it takes several in one call
 *  (or stands in place of a parameter), and it is the changed name's plural (objectPaths for objectPath) or its items hold
 *  every changed name, one they require among them (actors: {actorName, location}, but not for one actor moved again).
 *  Only what the family's variant in Params reads counts, for the names and for the list. */
FString FasterForm(const FMcpCapabilityRecord& Record, const TArray<FString>& Changed, const TSharedPtr<FJsonObject>& Params);

/** Notes a finished execute of Caller (a principal in one session), and gives Receipt its hint when this is the third
 *  success in a row of one capability (one variant of a family) whose parameters differ from the call before. A failure
 *  neither counts nor ends the run; the same call sent again (a poll) does not count. */
void Add(const FString& Caller, const FString& CapabilityId, const TSharedPtr<FJsonObject>& Params, bool bSuccess,
	const TSharedPtr<FJsonObject>& Receipt);
} // namespace McpRepeatedCallHint
