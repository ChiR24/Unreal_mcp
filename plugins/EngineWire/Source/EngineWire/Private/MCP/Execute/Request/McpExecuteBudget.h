#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

struct FMcpSemanticError;

// options.maxReplyChars (McpExecuteBudget.cpp): the caller's ceiling on one reply's size, for a client with a small
// context. Over it, the reply shrinks in a fixed order: its details and examples go, then its largest list goes out a
// page at a time, or every list in turn when the others alone are too large (the gateway's own pager, so nothing is
// lost), then its longest strings are cut, each marked, and last its largest fields are left out. Only a read of which
// nothing would be left is refused. Every cut is named in the reply's cuts. With select
// or omit the ceiling is held against what they keep (McpExecuteSelectPage.h), and these steps work on the rest. A
// picture (imageBase64) rides in its own content block: its length is not counted (the caller passes the ceiling plus
// that length), and no step cuts it or leaves it out.
namespace McpExecuteBudget
{
inline constexpr int32 MinChars = 1000;
inline constexpr int32 MaxChars = 100000;

/** A whole number of characters, 1 or more; false (OutError set, INVALID_OPTIONS) when not. */
bool Validate(const TSharedPtr<FJsonObject>& Options, FMcpSemanticError& OutError);

/** The ceiling the options set, or 0 without one. Below MinChars it is MinChars and above MaxChars that: a call that asked
 *  for 600 wants a small reply, and was refused before it ran. */
int32 Of(const TSharedPtr<FJsonObject>& Options);

/** First rung: a copy of Payload without its top-level details and examples when it is over Budget (a field the
 *  output schema requires stays). Each one dropped is named in OutCuts. */
TSharedPtr<FJsonObject> DropExtras(const TSharedPtr<FJsonObject>& Payload, const TSharedPtr<FJsonObject>& OutputSchema,
                                   int32 Budget, TArray<FString>& OutCuts);

/** Last rung: Payload becomes a copy whose longest strings are cut, at 8000 characters, then 4000, 1000 and 200, until it
 *  fits or Page makes it fit (paging its lists); each cut string ends with the number of characters cut. True when it fits. */
bool CutStrings(TSharedPtr<FJsonObject>& Payload, int32 Budget, TArray<FString>& OutCuts, const TFunction<bool()>& Page = TFunction<bool()>());
/** Payload becomes a copy without its largest top-level fields, taken one at a time until it fits Limit; the verdict,
 *  the message and what the output schema requires stay. Each field left out is named in OutCuts with its size and what
 *  to do: for a call that changed something nothing (refused, it read as a write that had failed, and sent again it ran
 *  twice or met what its first run had made), for a read (bRead) how to read it. What must stay and is too large by itself
 *  has its strings cut for the first, and refuses a read, as does one that would keep nothing but its verdict. */
bool DropLargest(TSharedPtr<FJsonObject>& Payload, const TSharedPtr<FJsonObject>& OutputSchema, int32 Limit, TArray<FString>& OutCuts, bool bRead = false);
/** What brings any call under a limit, for a refusal to suggest: keeping fields with options.select, and counting a
 *  list with options.aggregate where the output has one. Each names real fields of OutputSchema: a made-up name in an
 *  example is sent as it stands. */
TArray<FString> FitSuggestions(const TSharedPtr<FJsonObject>& OutputSchema);
} // namespace McpExecuteBudget
