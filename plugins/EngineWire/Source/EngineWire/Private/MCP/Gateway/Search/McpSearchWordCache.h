#pragma once

#include "CoreMinimal.h"

// A text's search words (McpSearchWords), split once and kept. The match rules ask every record's summary, topics,
// family, domain and parent whether it holds each word of a request: split anew each time, a ten-word request split
// the whole catalog's prose ten times over and took two seconds a search. The catalog's texts are a few thousand, so
// they stay; past McpSearchWordCacheLimit texts (a caller matching arbitrary text) a text is split without being kept.
constexpr int32 McpSearchWordCacheLimit = 65536;

struct FMcpTextWords
{
	TArray<FString> Words;  // in order, as McpSearchWords gives them
	TSet<FString> Set;      // the same, for membership
};

/** Text's words. The reference stays good until the next call on this thread for a text past the limit. */
const FMcpTextWords& McpSearchWordsOf(const FString& Text);
