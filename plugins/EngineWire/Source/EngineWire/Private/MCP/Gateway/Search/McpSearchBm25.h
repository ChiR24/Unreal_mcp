#pragma once

#include "CoreMinimal.h"

class FMcpCapabilityStore;
struct FMcpCapabilityRecord;

// Field-weighted BM25 (BM25F: Robertson, Zaragoza and Taylor, CIKM 2004) over the capability catalog, for search
// (McpSearchBm25.cpp). Each record has five fields; a word counts in each field with that field's weight, length
// normalised against the field's mean length, and the summed term frequency saturates once (k1) per word. The match
// rules (McpNativeGatewaySearchMatch.h) read a request as the catalog names it; BM25 also ranks a request worded in
// words of its own. Mirrored by tests/eval/native-rerank.ts, which reads these constants from here.

/** A record field BM25 scores, in the order of McpBm25FieldWeights. */
enum class EMcpSearchField : uint8
{
	Names,   // the action of the id and of each alias
	Topics,
	Summary,
	WhenToUse,
	Context, // family, domain and parent tool
	Count
};
constexpr int32 McpSearchFieldCount = static_cast<int32>(EMcpSearchField::Count);

/** Term-frequency saturation and length normalisation, the usual BM25 values. */
constexpr double McpBm25K1 = 1.2;
constexpr double McpBm25B = 0.75;
/** Each field's weight in a record's term frequency: a word the record's names or topics hold says more than its prose. */
constexpr double McpBm25FieldWeights[McpSearchFieldCount] = { 3.0, 3.0, 1.0, 0.5, 1.0 };

struct FMcpSearchBm25Record
{
	TMap<FString, int32> Counts[McpSearchFieldCount];
	int32 Lengths[McpSearchFieldCount] = {};
	/** Every word of every field. */
	TSet<FString> Words;
	/** The words of the record's own action ("set_actor_collision" -> set, actor, collision). */
	TSet<FString> Own;
};

/** The catalog indexed once: a record per store record, in store order, and each word's inverse document frequency. */
class FMcpSearchBm25Index
{
public:
	static const FMcpSearchBm25Index& Get(const FMcpCapabilityStore& Store);
	explicit FMcpSearchBm25Index(const TArray<FMcpCapabilityRecord>& Records);

	const TArray<FMcpSearchBm25Record>& GetRecords() const { return Records; }
	/** log(1 + (N - n + 0.5) / (n + 0.5)) for a word n of the N records hold; 0 for a word none holds. */
	double Idf(const FString& Word) const;
	/** The record's BM25 for the query words, each field weighted by Weights. */
	double Score(const FMcpSearchBm25Record& Record, const TArray<FString>& Words, const double (&Weights)[McpSearchFieldCount]) const;

private:
	TArray<FMcpSearchBm25Record> Records;
	TMap<FString, double> Idfs;
	double AverageLengths[McpSearchFieldCount] = {};
};

/** The folded content words of a record's text, its CamelCase split first ('SoundCue' -> sound, cue), in order. */
void McpSearchBm25Terms(const FString& Text, TArray<FString>& OutTerms);
