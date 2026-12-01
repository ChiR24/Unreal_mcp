// McpNativeGatewaySearchMatch.h — word-level match rules for the native gateway search
//
// The gateway's own rule-based ranker, copied for the eval gate by
// tests/eval/native-ranker.ts, which reads the function words here and the
// intent words in Search/McpSearchIntent.cpp. Matching is WORD-level, never
// substring: "move" must not hit `remove_*`, a whole request found in a topic or
// summary must sit on word boundaries there ("link pins" is not in "unlink pins"),
// and a namespace word must not make every record under it look like a hit. A record's declared aliases are its own
// names, so a verb the action does not carry ("move actor" ->
// control_actor.move_actor) still lands. One alias scores at a time: words spread
// over several aliases name no single action (McpSearchActionWords). Function words are dropped from the
// query, and regular plurals/inflections fold on both the query and the record
// text, so "list actors" meets "actor".

#pragma once

#include "CoreMinimal.h"

struct FMcpCapabilityRecord;
struct FMcpJoinedSpan;

/** Lowercase ASCII alphanumeric runs of Text, folded, in order (`searchWords`). */
void McpSearchWords(const FString& Text, TArray<FString>& OutWords);

/** Whether the folded Word is a closed-class function word ("the", "of", "which"), which names nothing to match. */
bool McpSearchIsFunctionWord(const FString& Word);

/** Query words minus closed-class function words, duplicates collapsed (first occurrence wins). */
void McpSearchContentWords(const TArray<FString>& AllWords, TArray<FString>& OutContent);

struct FMcpSearchMatch
{
	int32 Score = 0;
	/** Rules that fired, in fixed rule order regardless of which pass fired them. */
	TArray<FString> Reasons;
};

/**
 * Score one record against the lowercase trimmed Query, its full word list and
 * its content words. bLeadIsAction: the first content word is some record's whole
 * action (McpSearchIsWholeAction). GenericWords: McpSearchGenericWords. Returns false
 * when no rule fired, in which case the record is not a result at all.
 */
bool McpSearchScoreRecord(
	const FMcpCapabilityRecord& Record, const FString& Query,
	const TArray<FString>& AllWords, const TArray<FString>& ContentWords, bool bLeadIsAction,
	const TSet<FString>& GenericWords, FMcpSearchMatch& Out);

/**
 * The same, with the query's joined spans (Search/McpSearchCamelCase.h) built once for every record: a topic or summary
 * word that is a span of the query written whole ('SoundCue' for "sound cue") counts for each word of the span.
 */
bool McpSearchScoreRecord(
	const FMcpCapabilityRecord& Record, const FString& Query,
	const TArray<FString>& AllWords, const TArray<FString>& ContentWords, bool bLeadIsAction,
	const TSet<FString>& GenericWords, const TArray<FMcpJoinedSpan>& Spans, FMcpSearchMatch& Out);
