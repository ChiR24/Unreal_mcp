#pragma once

#include "CoreMinimal.h"

// A text's search words (McpSearchWords) and the words of the names it spells (McpSearchNameWords), split once and kept.
// The match rules ask every record's summary, topics, family, domain and parent whether it holds each word of a
// request: split anew each time, a ten-word request split the whole catalog's prose ten times over and took two seconds
// a search (the summary's names alone, split anew, took a third of a second). The catalog's texts are a few thousand,
// so they stay; past McpSearchWordCacheLimit texts (a caller matching arbitrary text) a text is split without being kept.
constexpr int32 McpSearchWordCacheLimit = 65536;

struct FMcpTextWords
{
	TArray<FString> Words;  // in order, as McpSearchWords gives them
	TSet<FString> Set;      // the same, for membership
	TArray<FString> Names;  // the words of its runs that open with a capital, in order (McpSearchNameWords)
};

/** Text's words. The reference stays good until the next call on this thread for a text past the limit. */
const FMcpTextWords& McpSearchWordsOf(const FString& Text);
