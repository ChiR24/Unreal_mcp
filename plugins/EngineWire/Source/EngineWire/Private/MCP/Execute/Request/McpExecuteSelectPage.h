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
/** True when the options carry select or omit: the reply is trimmed to what the caller asked to read. (Wants is also
 *  true for the options that only ride to the receipt with them.) */
bool Trims(const TSharedPtr<FJsonObject>& Options);
/** The select and omit of Options alone, null when they carry neither: what the call that reads a result's next page
 *  repeats, so a page read with the page block's own call is trimmed as the first was. */
TSharedPtr<FJsonObject> TrimOptions(const TSharedPtr<FJsonObject>& Options);
/**
 * The characters Data comes to as the options' select and omit shape it, or -1 when they carry neither. A reply is
 * judged on what the caller reads, as its pages are: one whose kept fields fit a limit is not too large for it
 * whatever it leaves out. A call that asked for three fields under options.maxReplyChars was refused over a list
 * it had asked not to be sent.
 */
int64 CharsAsRead(const TSharedPtr<FJsonObject>& Options, const TSharedPtr<FJsonObject>& Data);
} // namespace McpExecuteSelect
