#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

// The default page (McpReplyPageChars) is meant to hold that much of what the caller reads. With options.select or
// options.omit the reply keeps only part of each row, so a page measured on the whole rows held a fraction of it: a
// level read as label, location and bounds came back 10 actors a page. McpExecuteSelectPage.cpp.
namespace McpExecuteSelect
{
/**
 * The page size, in characters of Data's whole rows, whose rows come to about PageChars once select and omit are
 * applied: PageChars without select or omit, else PageChars scaled by the whole size over the selected size, never
 * below PageChars and never past McpReplyCharBudget (a page of whole rows must still pass the safety limit).
 */
int32 PageCharsFor(const TSharedPtr<FJsonObject>& Options, const TSharedPtr<FJsonObject>& Data, int32 PageChars);
} // namespace McpExecuteSelect
