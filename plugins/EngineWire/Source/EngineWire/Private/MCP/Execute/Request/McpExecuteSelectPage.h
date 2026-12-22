#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

// A reply under options.select / options.omit is judged on what the caller reads of it: its limits (the receipt
// builder holds them against CharsAsRead) and its pages (the pager sizes every row with ItemCharsRead). Measured on
// the whole rows, a page held a fraction of what was asked for: a level read as label, location and bounds came back
// 10 actors a page. McpExecuteSelectPage.cpp.
namespace McpExecuteSelect
{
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
/**
 * The room a part of a result takes in a reply, for the pager, which holds the result as the handler sent it: its
 * whole size, or under select and omit what they keep of it. A path names the data as the reply shows it, where a
 * field the output schema does not declare sits under details, so the part is read in both places and the two
 * readings are added: an upper bound, never more than the whole.
 */
int64 CharsRead(const TSharedPtr<FJsonObject>& Options, const TSharedPtr<FJsonObject>& Data);
/** The items of the top-level list Field, sized the same way: their own characters, without the list around them; 0
 *  when the options keep nothing of the list. */
int64 ListCharsRead(const TSharedPtr<FJsonObject>& Options, const FString& Field, const TArray<TSharedPtr<FJsonValue>>& Items);
/** One item of that list, sized the same way. */
int64 ItemCharsRead(const TSharedPtr<FJsonObject>& Options, const FString& Field, const TSharedPtr<FJsonValue>& Item);
} // namespace McpExecuteSelect
